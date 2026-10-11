"""Serial verification of `deploy` (ticket 6). Needs pyserial, the board on COM16 and the
debug probe (a finished burn is made with openocd, see burn_test.py sim-cut).
Usage: python -I tests/serial/deploy_test.py [COM16]
!! The bench supply MUST be off or disconnected: this test switches a gate on. !!
Run it on a freshly reset board (openocd: init; reset run; exit): the first check is
`deploy` before any burn finished. A finished burn is made by driving GP10 (door 1 switch)
low through the SIO output enable; the same checks hold for a burn that ended with `abort`
once the abort slice is merged.
Every step has a hard timeout; teardown always sends abort + status, and releases GP10.
COM15 is the debug probe and is never opened."""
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

fails = []
OPENOCD = os.path.expanduser("~/.pico-sdk/openocd/0.12.0+dev")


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


def status(ser):
    r = send(ser, "status")
    st = {"gates": {}, "raw": r}
    for line in r:
        m = re.match(r"#DOOR (\d) rear=(on|off) backup=(on|off) switch=(\w+)", line)
        if m:
            d = int(m.group(1))
            st["gates"][(d, "rear")] = m.group(2) == "on"
            st["gates"][(d, "backup")] = m.group(3) == "on"
        m = re.match(r"#RUN (\d+)", line)
        if m:
            st["run"] = int(m.group(1))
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


def openocd(cmds, timeout=30):
    cmd = [OPENOCD + "/openocd.exe", "-s", OPENOCD + "/scripts", "-f", "interface/cmsis-dap.cfg",
           "-f", "target/rp2350.cfg", "-c", "adapter speed 5000", "-c", "init"]
    for c in cmds:
        cmd += ["-c", c]
    cmd += ["-c", "exit"]
    return subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)


def pad(released):
    # SIO GPIO_OE_SET 0xd0000038 / GPIO_OE_CLR 0xd0000040, bit 10 = GP10 = door 1 switch
    return "mww %s 0x400" % ("0xd0000038" if released else "0xd0000040")


def main():
    ser = open_port()
    try:
        read_lines(ser, 1.5)        # banner + header
        st = status(ser)
        check("start: fresh board (RUN 0, all gates off)", st.get("run") == 0 and all_off(st), st["raw"])

        # --- no burn finished yet ---
        r = send(ser, "deploy ok")
        check("deploy ok right after boot -> ERR", len(r) == 1 and r[0].startswith("ERR"), r)
        r = send(ser, "deploy fail some note")
        check("deploy fail right after boot -> ERR, no DEPLOY line", len(r) == 1 and r[0].startswith("ERR"), r)
        for bad in ("deploy", "deploy maybe", "deploy yes now"):
            r = send(ser, bad)
            check("bad verdict -> ERR, no DEPLOY line: " + repr(bad), len(r) == 1 and r[0].startswith("ERR"), r)

        # --- a burn that is running is not finished ---
        send(ser, "meta 204 2450 first")
        r = send(ser, "burn 1 rear")
        check("burn 1 rear -> OK", r == ["OK"], r)
        r = send(ser, "deploy ok")
        check("deploy while the first burn still runs -> ERR", len(r) == 1 and r[0].startswith("ERR"), r)

        # --- first burn finishes (simulated release of the door 1 switch) ---
        time.sleep(0.5)
        res = openocd([pad(True)])
        check("openocd release ran", res.returncode == 0, res.stderr[-300:])
        lines = read_lines(ser, 1.5)
        openocd([pad(False)])
        csv = [l for l in lines if re.match(r"^1,1,rear,.*,CUT,", l)]
        check("burn 1 finished with one CUT line", len(csv) == 1, lines)

        r = send(ser, "deploy ok")
        check("deploy ok -> DEPLOY,1,ok, + OK", r == ["DEPLOY,1,ok,", "OK"], r)
        r = send(ser, "deploy fail some, note")
        check("deploy fail some, note -> sanitised note", r == ["DEPLOY,1,fail,some; note", "OK"], r)
        r = send(ser, 'DEPLOY Fail door "stuck", twice  here')
        check("case-insensitive, quotes and commas sanitised, inner spaces kept",
              r == ["DEPLOY,1,fail,door 'stuck'; twice  here", "OK"], r)
        r = send(ser, "deploy ok")
        check("repeating deploy adds a line each time", r == ["DEPLOY,1,ok,", "OK"], r)
        st = status(ser)
        check("deploy changed nothing: gates off, BURN idle, RUN 1",
              all_off(st) and st.get("burn") == "idle" and st.get("run") == 1, st["raw"])

        # --- second burn: while it runs deploy still refers to run 1; once finished to run 2 ---
        send(ser, "meta 204 2450 second")
        r = send(ser, "burn 1 rear")
        check("second burn -> OK", r == ["OK"], r)
        r = send(ser, "deploy ok while running")
        check("deploy during burn 2 still refers to run 1", r == ["DEPLOY,1,ok,while running", "OK"], r)
        time.sleep(0.5)
        openocd([pad(True)])
        lines = read_lines(ser, 1.5)
        openocd([pad(False)])
        check("burn 2 finished with one CUT line",
              len([l for l in lines if re.match(r"^2,1,rear,.*,CUT,", l)]) == 1, lines)
        r = send(ser, "deploy fail second")
        check("after burn 2 deploy refers to run 2", r == ["DEPLOY,2,fail,second", "OK"], r)
    finally:
        try:
            openocd([pad(False)])   # release GP10
        except Exception as e:  # noqa
            check("teardown: release GP10", False, repr(e))
        try:
            ser.write(b"abort\r\n")
            read_reply(ser, 2)
            st = status(ser)
            check("teardown: all gates off, BURN idle", all_off(st) and st.get("burn") == "idle", st["raw"])
        except Exception as e:  # noqa
            check("teardown", False, repr(e))
        ser.close()


main()
print("FAILED: %d" % len(fails) if fails else "ALL PASS")
sys.exit(1 if fails else 0)
