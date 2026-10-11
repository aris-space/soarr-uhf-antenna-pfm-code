"""Serial verification of `abort` during a burn (ticket 4). Needs pyserial and the board on COM16.
Usage: python -I tests/serial/abort_test.py [COM16]
!! The bench supply MUST be off or disconnected: this test switches gates on. !!
No switch is wired: the pull-up reads "stowed", so the burn runs until `abort`.
Covers: meta -> burn -> wait -> abort gives exactly one ABORT CSV line (no GATE line) with a plausible
t_cut_ms and correct P/E; the CLI answers during the burn; status afterwards shows gates off, meta
consumed, run counter +1; abort right after burn; abort with nothing running; raw gate abort unchanged.
Every case has a hard timeout; teardown always sends abort + status. COM15 is the debug probe and is
never opened."""
import re
import sys
import time
import serial

argv = sys.argv[1:]
PORT = argv[0] if argv else "COM16"
if PORT.upper() == "COM15":
    sys.exit("COM15 is the debug probe, refusing")

CSV_RE = re.compile(r"^\d+,\d,(rear|backup),")
fails = []


def read_reply(ser, timeout=3.0, extra=0.0):
    """Lines up to and including the first OK/ERR line, then `extra` more seconds of lines (the CSV
    line of a burn abort comes from the burn task and may arrive on either side of the OK)."""
    lines, buf, end = [], b"", time.time() + timeout
    got_reply = False
    while time.time() < end:
        chunk = ser.read(256)
        if chunk:
            buf += chunk
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                line = raw.decode("ascii", "replace").strip("\r")
                if line:
                    lines.append(line)
                    if not got_reply and line.startswith(("OK", "ERR")):
                        got_reply = True
                        end = min(end, time.time() + extra)
    if not got_reply:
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


def send(ser, text, timeout=3.0, extra=0.0):
    ser.write(text.encode("ascii") + b"\r\n")
    return read_reply(ser, timeout, extra)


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


def main():
    ser = open_port()
    try:
        read_lines(ser, 1.5)            # banner and header
        st0 = status(ser)
        check("start: all gates off, BURN idle", all_off(st0) and st0.get("burn") == "idle", st0["raw"])
        run0 = st0.get("run", -1)
        if st0.get("meta") != "none":
            sys.exit("a meta is still pending from an earlier run (it cannot be cleared): reset the board first "
                     "(openocd: init; reset run; exit)")

        # --- meta -> burn -> wait -> abort ---------------------------------------------------
        r = send(ser, "meta 204 2450 abort test")
        check("meta -> OK", r == ["OK"], r)
        t_start = time.time()
        r = send(ser, "burn 1 rear")
        check("burn 1 rear -> OK", r == ["OK"], r)
        t_burn_ok = time.time()

        time.sleep(1.0)
        tt = time.time()
        r = send(ser, "help", 2.0)
        check("help answers during the burn (< 1 s)", r[-1] == "OK" and time.time() - tt < 1.0, r)
        st = status(ser)
        check("status answers during the burn: running door 1 rear",
              st.get("burn") == "running door=1 res=rear" and st.get("switch1") == "stowed", st["raw"])
        time.sleep(1.5)
        lines = read_lines(ser, 0.5)
        check("no CSV line before the abort (no cut)", not any(CSV_RE.match(l) for l in lines), lines)

        t_abort_sent = time.time()
        r = send(ser, "abort", 3.0, extra=1.0)
        t_abort_done = time.time()
        check("abort reply ends with OK", "OK" in r and not any(l.startswith("ERR") for l in r) and "<TIMEOUT>" not in r, r)
        csv = [l for l in r if CSV_RE.match(l)]
        check("exactly one CSV line, no GATE line", len(csv) == 1 and not any(l.startswith("GATE") for l in r), r)
        check("nothing else besides CSV line and OK", sorted(l for l in r if l != "OK" and not CSV_RE.match(l)) == [], r)
        if csv:
            m = re.fullmatch(r'(\d+),1,rear,204,2450,499\.8,(\d+),(\d+\.\d),ABORT,"abort test"', csv[0])
            check("CSV line: door 1, rear, I 204, V 2450, P 499.8 (204 x 2450 / 1000), ABORT, note", m is not None, csv[0])
            if m:
                check("run number is the counter after the burn", int(m.group(1)) == run0 + 1, csv[0])
                tc = int(m.group(2))
                lo = (t_abort_sent - t_burn_ok) * 1000 - 50
                hi = (t_abort_done - t_start) * 1000 + 50
                check("t_cut_ms = time from t0 to abort (host-side bounds)", lo <= tc <= hi, (tc, lo, hi))
                check("t_cut_ms is plausible (about 3 s)", 2500 <= tc <= 4500, tc)
                e_expected = 499.8 * tc / 1000.0   # E = P * t / 1000, e.g. 3000 ms -> 1499.4 mJ
                check("E_mJ = 499.8 mW x t_cut (1 decimal)", abs(float(m.group(3)) - e_expected) < 0.5 + 0.0005 * e_expected,
                      (m.group(3), e_expected))
        st = status(ser)
        check("after abort: all gates off, BURN idle", all_off(st) and st.get("burn") == "idle", st["raw"])
        check("after abort: meta consumed", st.get("meta") == "none", st["raw"])
        check("after abort: run counter +1", st.get("run") == run0 + 1, st.get("run"))
        lines = read_lines(ser, 0.5)
        check("no second CSV line later", not any(CSV_RE.match(l) for l in lines), lines)

        r = send(ser, "deploy ok")
        check("deploy ok after an aborted burn -> DEPLOY,<run>,ok, then OK", r == ["DEPLOY,%d,ok," % (run0 + 1), "OK"], r)

        # --- abort again: nothing running -----------------------------------------------------
        r = send(ser, "abort", 3.0, extra=0.5)
        check("abort with nothing running -> ERR, no CSV", r[-1].startswith("ERR") and not any(CSV_RE.match(l) for l in r), r)

        # --- abort at once after burn, meta given during the burn stays pending -----------------
        send(ser, "meta 250 3000 quick one")
        ser.write(b"burn 4 backup\r\nmeta 171 2100 next\r\nabort\r\n")     # three commands in one write
        lines = read_lines(ser, 2.0)
        csv = [l for l in lines if CSV_RE.match(l)]
        check("burst burn+meta+abort: one ABORT CSV line", len(csv) == 1 and csv[0].split(",")[8] == "ABORT", lines)
        if csv:
            m = re.fullmatch(r'(\d+),4,backup,250,3000,750\.0,(\d+),(\d+\.\d),ABORT,"quick one"', csv[0])
            check("CSV line: door 4 backup, P 750.0 (250 x 3000 / 1000), ABORT, note", m is not None, csv[0])
            check("t_cut_ms small after an immediate abort", m is not None and int(m.group(2)) < 1500, csv[0])
        st = status(ser)
        check("after burst: gates off, idle, run +2, meta (given during the burn) pending",
              all_off(st) and st.get("burn") == "idle" and st.get("run") == run0 + 2 and st.get("meta") == "pending", st["raw"])

        # --- raw gate abort is unchanged ---------------------------------------------------------
        r = send(ser, "gate 2 backup on")
        check("gate 2 backup on -> OK", r == ["OK"], r)
        time.sleep(0.5)
        r = send(ser, "abort", 3.0, extra=0.5)
        check("abort of a raw gate: GATE line + OK, no CSV",
              len(r) == 2 and re.fullmatch(r"GATE,2,backup,off,\d+", r[0]) and r[1] == "OK" and not any(CSV_RE.match(l) for l in r), r)
        st = status(ser)
        check("after raw abort: gates off, run counter unchanged", all_off(st) and st.get("run") == run0 + 2, st["raw"])
    finally:
        try:
            ser.write(b"abort\r\n")
            read_reply(ser, 2, extra=0.5)
            st = status(ser)
            check("teardown: all gates off, BURN idle", all_off(st) and st.get("burn") == "idle", st["raw"])
        except Exception as e:  # noqa
            check("teardown", False, repr(e))
        ser.close()


main()
print("FAILED: %d" % len(fails) if fails else "ALL PASS")
sys.exit(1 if fails else 0)
