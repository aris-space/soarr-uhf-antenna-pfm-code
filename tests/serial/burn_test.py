"""Serial verification of meta + burn (ticket 3). Needs pyserial and the board on COM16.
Usage: python -I tests/serial/burn_test.py [COM16] [--mode MODE]
!! The bench supply MUST be off or disconnected: this test switches a gate on. !!
Modes:
  basic         (default) header after banner, meta, burn start, refusals, CLI responsive,
                teardown with abort + status.
  leave-running as basic up to the running burn, then leaves WITHOUT abort: reboot the
                board with openocd afterwards, then run --mode after-reboot.
  after-reboot  status must show all gates off, BURN idle, RUN 0, META none.
  sim-cut       needs the debug probe: forces the switch input of door 1 low through the
                output enable (SIO OE bit 10: drives the pin low, no switch needed) with openocd while a
                burn runs: first a short glitch (must be ignored), then a real release
                (must end the burn as CUT with one CSV line).
Every case has a hard timeout; teardown always sends abort + status. COM15 is the debug probe
and is never opened."""
import os
import re
import subprocess
import sys
import time
import serial

argv = sys.argv[1:]
MODE = "basic"
if "--mode" in argv:
    i = argv.index("--mode")
    MODE = argv[i + 1]
    del argv[i:i + 2]
PORT = argv[0] if argv else "COM16"
if PORT.upper() == "COM15":
    sys.exit("COM15 is the debug probe, refusing")

HEADER = "run,door,res,I_mA,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note"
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
# SIO base 0xd0000000: GPIO_OE_SET 0x038, GPIO_OE_CLR 0x040 (RP2350). Bit 10 = GP10.


def openocd(cmds, timeout=30):
    cmd = [OPENOCD + "/openocd.exe", "-s", OPENOCD + "/scripts", "-f", "interface/cmsis-dap.cfg",
           "-f", "target/rp2350.cfg", "-c", "adapter speed 5000", "-c", "init"]
    for c in cmds:
        cmd += ["-c", c]
    cmd += ["-c", "exit"]
    return subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)


def pad(released):
    """openocd command: simulate door 1's switch (GP10, no switch wired). released=True drives
    the pin low through the SIO output enable (OE_SET bit 10, output value is 0), False lets it
    go again (OE_CLR) so the pull-up reads high = stowed. (The pad pull-down does not work:
    RP2350 erratum E9, a floating pin keeps reading high.) Two consecutive writes in one openocd
    session are a few ms apart, which is what the glitch test relies on."""
    return "mww %s 0x400" % ("0xd0000038" if released else "0xd0000040")


def main():
    ser = open_port()
    try:
        if MODE == "after-reboot":
            time.sleep(1.0)
            ser.read(4096)
            st = status(ser)
            check("after reboot: all gates off", all_off(st), st["raw"])
            check("after reboot: BURN idle", st.get("burn") == "idle", st.get("burn"))
            check("after reboot: RUN 0, META none", st.get("run") == 0 and st.get("meta") == "none", st)
            return

        # --- banner with every connection, header at most once (only the first connection after a
        # boot gets it; header_test.py checks the exact rule with a reset) ---
        lines = read_lines(ser, 2.0)
        bi = [i for i, l in enumerate(lines) if l.startswith("# burn-rig")]
        hi = [i for i, l in enumerate(lines) if l == HEADER]
        check("banner seen after connect", len(bi) == 1, lines)
        check("CSV header at most once, right after the banner if present",
              len(hi) <= 1 and (not hi or (bool(bi) and hi[0] > bi[0] and all(l.startswith("#") for l in lines[bi[0]:hi[0]]))), lines)
        check("nothing but # lines and the header were printed", all(l.startswith("#") or l == HEADER for l in lines), lines)

        st0 = status(ser)
        check("start: all gates off, BURN idle", all_off(st0) and st0.get("burn") == "idle", st0["raw"])
        run0 = st0.get("run", -1)
        if st0.get("meta") != "none":
            ser.write(b"abort\r\n")
            sys.exit("a meta is still pending from an earlier run (it cannot be cleared): reset the board first "
                     "(openocd: init; reset run; exit)")

        # --- refusals that are needed for the burn to work at all ---
        r = send(ser, "meta abc 1")
        check("meta with a non-number -> ERR", len(r) == 1 and r[0].startswith("ERR"), r)
        r = send(ser, "meta 204")
        check("meta with one value -> ERR", len(r) == 1 and r[0].startswith("ERR"), r)
        st = status(ser)
        check("bad meta left nothing pending", st.get("meta") == "none", st["raw"])

        r = send(ser, "burn 1 rear")
        check("burn without meta -> ERR", len(r) == 1 and r[0].startswith("ERR"), r)
        st = status(ser)
        check("refused burn: gates off, run counter unchanged", all_off(st) and st.get("run") == run0, st["raw"])

        # --- meta then burn ---
        r = send(ser, "meta 204.5 2450 R=12 ohm  21C")
        check("meta with decimals and a note -> OK", r == ["OK"], r)
        st = status(ser)
        check("status: META pending", st.get("meta") == "pending", st["raw"])
        r = send(ser, "meta 204 2450 first try")
        check("meta overwrites -> OK", r == ["OK"], r)

        for bad in ("burn", "burn 1", "burn 5 rear", "burn 1 front", "burn 1 rear now"):
            r = send(ser, bad)
            check("bad args -> ERR: " + repr(bad), len(r) == 1 and r[0].startswith("ERR"), r)
        st = status(ser)
        check("bad burn args consumed nothing", st.get("meta") == "pending" and st.get("run") == run0 and all_off(st), st["raw"])

        t_start = time.time()
        r = send(ser, "burn 1 rear")
        check("burn 1 rear -> OK", r == ["OK"], r)
        t0 = time.time()
        st = status(ser)
        check("status: burn running on door 1 rear", st.get("burn") == "running door=1 res=rear", st["raw"])
        check("status: only gate 1 rear is on", [k for k, v in st["gates"].items() if v] == [(1, "rear")], st["raw"])
        check("run counter incremented", st.get("run") == run0 + 1, st.get("run"))
        check("meta consumed by the burn", st.get("meta") == "none", st["raw"])

        # --- exclusion and responsiveness while the burn runs ---
        for cmd in ("burn 2 rear", "gate 2 rear on", "gate 1 rear on", "gate 1 rear off"):
            r = send(ser, cmd)
            check("refused during burn: " + cmd, len(r) == 1 and r[0].startswith("ERR"), r)
        check("...burn still running, gate still on", status(ser).get("burn") == "running door=1 res=rear")
        r = send(ser, "meta 250 3000 for the next one")
        check("meta accepted during a burn (pending for the next)", r == ["OK"], r)
        tt = time.time()
        r = send(ser, "help", 2.0)
        check("CLI responsive during burn (help < 1 s)", r[-1] == "OK" and time.time() - tt < 1.0, r)
        lines = read_lines(ser, 1.0)
        check("no CSV line while the switch stays stowed", not any(CSV_RE.match(l) for l in lines), lines)
        st = status(ser)
        check("still running after 1 s, switch stowed", st.get("burn", "").startswith("running") and st.get("switch1") == "stowed", st["raw"])

        if MODE == "leave-running":
            print("LEFT RUNNING on purpose: reboot the board now (openocd init; reset run; exit)")
            return

        if MODE == "sim-cut":
            # glitch: low then back to normal in one openocd session (a few ms apart)
            res = openocd(["set a [clock microseconds]", pad(True), pad(False), "set b [clock microseconds]", "echo \"glitch_us [expr {$b-$a}]\""])
            check("openocd glitch ran", res.returncode == 0, res.stderr[-300:])
            gm = re.search(r"glitch_us (\d+)", res.stdout + res.stderr)
            check("glitch was shorter than the 10 ms debounce (openocd-measured)", gm is not None and int(gm.group(1)) < 10000,
                  gm.group(0) if gm else res.stderr[-200:])
            if gm:
                print("INFO glitch width %s us" % gm.group(1))
            lines = read_lines(ser, 0.5)
            check("glitch ignored: no CSV line", not any(CSV_RE.match(l) for l in lines), lines)
            st = status(ser)
            check("glitch ignored: burn still running", st.get("burn", "").startswith("running"), st["raw"])
            # real release
            t_rel = time.time()
            res = openocd([pad(True)])
            t_rel_done = time.time()
            check("openocd release ran", res.returncode == 0, res.stderr[-300:])
            lines = read_lines(ser, 1.5)
            csv = [l for l in lines if CSV_RE.match(l)]
            check("exactly one CSV line", len(csv) == 1, lines)
            if csv:
                m = re.fullmatch(r'(\d+),1,rear,204,2450,499\.8,(\d+),(\d+\.\d),CUT,"first try"', csv[0])
                check("CSV line has the expected shape/fields", m is not None, csv[0])
                if m:
                    tc = int(m.group(2))
                    lo = (t_rel - t0) * 1000 - 50
                    hi = (t_rel_done - t_start) * 1000 + 50
                    check("t_cut_ms lies inside the host-side bounds", lo <= tc <= hi, (tc, lo, hi))
                    e_expected = 499.8 * tc / 1000.0
                    check("E_mJ consistent with P and t_cut", abs(float(m.group(3)) - e_expected) < 0.5 + 0.0005 * e_expected, (m.group(3), e_expected))
            st = status(ser)
            check("after the cut: gate off, BURN idle", all_off(st) and st.get("burn") == "idle", st["raw"])
            check("meta given during the burn is still pending", st.get("meta") == "pending", st["raw"])
            openocd([pad(False)])      # restore the input
            check("switch input restored to stowed", status(ser).get("switch1") == "stowed")
    finally:
        if MODE not in ("leave-running", "after-reboot"):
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
