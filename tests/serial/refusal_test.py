"""Serial verification of the refusal rules and meta semantics (ticket 5). Needs pyserial, the
board on COM16 and the debug probe (openocd) for the parts that need a switch state.
Usage: python -I tests/serial/refusal_test.py [COM16]
!! The bench supply MUST be off or disconnected: this test switches gates on. !!
Start on a freshly reset board (no meta pending). The test starts a burn, so it ends by
resetting the board with openocd (gates are off at boot).

What it checks (ticket criteria):
  - burn without meta -> ERR, nothing consumed; burn while a raw gate is on -> ERR, meta kept
  - gate during a burn -> ERR
  - meta twice keeps the second, decimals accepted (seen in the CSV line of the burn)
  - note with commas and quotes comes out sanitised in the CSV line
  - bad door / position arguments -> ERR (burn, gate), nothing consumed
  - switch already released -> burn refused, meta kept (the switch is faked by driving GP10
    low through the SIO output enable with openocd; same trick as burn_test.py sim-cut)
The CUT line is the only way to see the stored meta before the abort slice exists.
Every step has a hard timeout; teardown always sends abort + status. COM15 is never opened."""
import os
import re
import subprocess
import sys
import time
import serial

argv = sys.argv[1:]
PORT = argv[0] if argv else "COM16"
if PORT.upper() == "COM15":
    sys.exit("COM15 is the debug probe, refusing")

CSV_RE = re.compile(r"^\d+,\d,(rear|backup),")
fails = []


def read_reply(ser, timeout=3.0):
    lines, buf, end = [], b"", time.time() + timeout
    while time.time() < end:
        chunk = ser.read(256)
        if not chunk:
            continue
        buf += chunk
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            line = raw.decode("ascii", "replace").strip("\r")
            if line:
                lines.append(line)
                if line.startswith(("OK", "ERR")):
                    return lines
    lines.append("<TIMEOUT>")
    return lines


def read_lines(ser, seconds):
    lines, buf, end = [], b"", time.time() + seconds
    while time.time() < end:
        chunk = ser.read(256)
        if not chunk:
            continue
        buf += chunk
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            line = raw.decode("ascii", "replace").strip("\r")
            if line:
                lines.append(line)
    return lines


def check(name, cond, detail=""):
    print(("PASS " if cond else "FAIL ") + name + ("" if cond else "  " + str(detail)))
    if not cond:
        fails.append(name)


def send(ser, text, timeout=3.0):
    ser.write(text.encode("ascii") + b"\r\n")
    return read_reply(ser, timeout)


def is_err(r):
    return len(r) == 1 and r[0].startswith("ERR")


def status(ser):
    r = send(ser, "status")
    st = {"gates": {}, "raw": r}
    for line in r:
        m = re.match(r"#DOOR (\d) rear=(on|off) backup=(on|off) switch=(\w+)", line)
        if m:
            d = int(m.group(1))
            st["gates"][(d, "rear")] = m.group(2) == "on"
            st["gates"][(d, "backup")] = m.group(3) == "on"
            st["switch%d" % d] = m.group(4)
        m = re.match(r"#RUN (\d+)", line)
        if m:
            st["run"] = int(m.group(1))
        m = re.match(r"#META (\w+)", line)
        if m:
            st["meta"] = m.group(1)
        m = re.match(r"#BURN (.*)", line)
        if m:
            st["burn"] = m.group(1)
    return st


def all_off(st):
    return len(st["gates"]) == 8 and not any(st["gates"].values())


def open_port():
    ser = None
    end = time.time() + 15
    while ser is None and time.time() < end:
        try:
            ser = serial.Serial(PORT, 115200, timeout=0.2, write_timeout=2)
            ser.dtr = True
        except serial.SerialException:
            time.sleep(0.3)
    if ser is None:
        sys.exit("cannot open " + PORT)
    return ser


OPENOCD = os.path.expanduser("~/.pico-sdk/openocd/0.12.0+dev")


def openocd(cmds, timeout=30):
    cmd = [OPENOCD + "/openocd.exe", "-s", OPENOCD + "/scripts", "-f", "interface/cmsis-dap.cfg",
           "-f", "target/rp2350.cfg", "-c", "adapter speed 5000", "-c", "init"]
    for c in cmds:
        cmd += ["-c", c]
    cmd += ["-c", "exit"]
    return subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)


def pad(released):
    """openocd command: fake door 1's switch (GP10, no switch wired). released=True drives the
    pin low through the SIO output enable (OE_SET bit 10), False lets it go again (OE_CLR)."""
    return "mww %s 0x400" % ("0xd0000038" if released else "0xd0000040")


def main():
    ser = open_port()
    try:
        read_lines(ser, 2.0)    # banner + header
        st0 = status(ser)
        check("start: all gates off, BURN idle", all_off(st0) and st0.get("burn") == "idle", st0["raw"])
        run0 = st0.get("run", -1)
        if st0.get("meta") != "none":
            sys.exit("a meta is still pending from an earlier run: reset the board first "
                     "(openocd: init; reset run; exit)")

        # --- burn without meta ---
        r = send(ser, "burn 1 rear")
        check("burn without meta -> ERR", is_err(r), r)
        st = status(ser)
        check("refused burn: gates off, run counter unchanged, no meta appeared",
              all_off(st) and st.get("run") == run0 and st.get("meta") == "none", st["raw"])

        # --- meta: decimals, overwrite, note with commas and quotes ---
        r = send(ser, "meta 100 1000 first, discarded")
        check("meta (first) -> OK", r == ["OK"], r)
        r = send(ser, 'meta 204.5 2450.25 R=12 Ohm, "dry", 21C')
        check("meta with decimals and a note with commas/quotes -> OK", r == ["OK"], r)
        check("status: META pending", status(ser).get("meta") == "pending")

        # --- bad arguments: ERR, meta kept ---
        for bad in ("burn", "burn 1", "burn 0 rear", "burn 5 rear", "burn x rear", "burn 1 front",
                    "burn 1 rear now", "gate 0 rear on", "gate 5 backup on", "gate 1 front on",
                    "gate 1 rear", "gate 1 rear maybe", "gate 1 rear on now"):
            check("bad args -> ERR: " + repr(bad), is_err(send(ser, bad)))
        st = status(ser)
        check("bad args consumed nothing, switched nothing",
              st.get("meta") == "pending" and st.get("run") == run0 and all_off(st), st["raw"])

        # --- burn while a raw gate is on: ERR, meta kept ---
        r = send(ser, "gate 3 backup on")
        check("raw gate on -> OK", r == ["OK"], r)
        check("burn while a raw gate is on -> ERR", is_err(send(ser, "burn 1 rear")))
        check("burn on the same channel while its raw gate is on -> ERR", is_err(send(ser, "burn 3 backup")))
        st = status(ser)
        check("refused burns kept meta and run counter",
              st.get("meta") == "pending" and st.get("run") == run0 and st.get("burn") == "idle", st["raw"])
        r = send(ser, "abort")
        check("abort turns the raw gate off", len(r) == 2 and r[0].startswith("GATE,3,backup,off,") and r[1] == "OK", r)

        # --- switch already released: ERR, meta kept (needs the probe) ---
        res = openocd([pad(True)])
        check("openocd: switch faked as released", res.returncode == 0, res.stderr[-300:])
        st = status(ser)
        check("status shows door 1 released", st.get("switch1") == "released", st["raw"])
        r = send(ser, "burn 1 rear")
        check("burn with the switch already released -> ERR", is_err(r), r)
        st = status(ser)
        check("refused (released): gates off, no burn, meta kept, run unchanged",
              all_off(st) and st.get("burn") == "idle" and st.get("meta") == "pending" and st.get("run") == run0, st["raw"])
        openocd([pad(False)])
        st = status(ser)
        check("switch restored to stowed", st.get("switch1") == "stowed", st["raw"])

        # --- the burn finally starts with the meta that survived all refusals ---
        t_start = time.time()
        r = send(ser, "burn 1 rear")
        check("burn 1 rear -> OK with the surviving meta", r == ["OK"], r)
        t0 = time.time()
        st = status(ser)
        check("burn running, run counter +1, meta consumed",
              st.get("burn") == "running door=1 res=rear" and st.get("run") == run0 + 1 and st.get("meta") == "none", st["raw"])
        for cmd in ("gate 2 rear on", "gate 1 rear on", "gate 1 rear off", "gate 4 backup off", "burn 2 rear"):
            check("refused during burn: " + cmd, is_err(send(ser, cmd)))
        st = status(ser)
        check("...burn still running, gate 1 rear still the only one on",
              st.get("burn", "").startswith("running") and [k for k, v in st["gates"].items() if v] == [(1, "rear")], st["raw"])

        # --- end the burn with a real cut and read back the stored meta ---
        t_rel = time.time()
        res = openocd([pad(True)])
        t_rel_done = time.time()
        check("openocd: release ran", res.returncode == 0, res.stderr[-300:])
        lines = read_lines(ser, 1.5)
        csv = [l for l in lines if CSV_RE.match(l)]
        check("exactly one CSV line", len(csv) == 1, lines)
        if csv:
            # P = 204.5 * 2450.25 / 1000 = 501.076 -> 501.1. The second meta won, the first is gone.
            m = re.fullmatch(r'(\d+),1,rear,204\.5,2450\.25,501\.1,(\d+),(\d+\.\d),CUT,"(.*)"', csv[0])
            check("CSV line carries the second meta (decimals kept)", m is not None, csv[0])
            if m:
                check("run number matches", int(m.group(1)) == run0 + 1, csv[0])
                check("note sanitised: commas -> ';', double quotes -> single quotes",
                      m.group(4) == "R=12 Ohm; 'dry'; 21C", m.group(4))
                tc = int(m.group(2))
                check("t_cut_ms inside the host-side bounds",
                      (t_rel - t0) * 1000 - 50 <= tc <= (t_rel_done - t_start) * 1000 + 50, tc)
            check("CSV line has exactly 10 fields (no comma from the note)",
                  csv[0].count(",") == 9, csv[0])
        openocd([pad(False)])
        st = status(ser)
        check("after the cut: gate off, BURN idle, switch stowed",
              all_off(st) and st.get("burn") == "idle" and st.get("switch1") == "stowed", st["raw"])

        # --- meta was consumed by the successful burn ---
        check("burn after the consumed meta -> ERR", is_err(send(ser, "burn 1 rear")))
        st = status(ser)
        check("...nothing started", st.get("run") == run0 + 1 and all_off(st) and st.get("meta") == "none", st["raw"])

        # --- the same sanitised note comes out in the ABORT line (needs the abort slice) ---
        check("meta for the abort case -> OK", send(ser, 'meta 171 2100 a,"b",c') == ["OK"])
        check("burn 2 backup -> OK", send(ser, "burn 2 backup") == ["OK"])
        time.sleep(0.3)
        ser.write(b"abort\r\n")
        lines = read_lines(ser, 1.5)
        csv = [l for l in lines if CSV_RE.match(l)]
        check("abort: exactly one CSV line", len(csv) == 1, lines)
        if csv:
            check("ABORT line carries the sanitised note",
                  re.fullmatch(r'\d+,2,backup,171,2100,359\.1,\d+,\d+\.\d,ABORT,"a;\'b\';c"', csv[0]) is not None, csv[0])
    finally:
        try:
            ser.write(b"abort\r\n")
            read_reply(ser, 2)
            st = status(ser)
            check("teardown: all gates off, BURN idle", all_off(st) and st.get("burn") == "idle", st["raw"])
        except Exception as e:  # noqa
            check("teardown", False, repr(e))
        ser.close()
        try:
            openocd([pad(False)])
            res = openocd(["reset run"])    # a burn was started: clear the board state
            print("INFO board reset, openocd rc=%s" % res.returncode)
        except Exception as e:  # noqa
            check("board reset", False, repr(e))


main()
print("FAILED: %d" % len(fails) if fails else "ALL PASS")
sys.exit(1 if fails else 0)
