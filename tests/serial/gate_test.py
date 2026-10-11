"""Serial verification of raw gate control (ticket 2). Needs pyserial and the board on COM16.
Usage: python -I tests/serial/gate_test.py [COM16]
!! The bench supply MUST be off or disconnected: this test switches every gate on and off. !!
Every case has a hard timeout; teardown always sends abort + status and requires all gates off.
Never use the debug probe port (COM15)."""
import re
import sys
import time
import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM16"
if PORT.upper() == "COM15":
    sys.exit("COM15 is the debug probe, refusing")

fails = []
RES = ("rear", "backup")


def read_reply(ser, timeout=3.0):
    """Collect lines until one starting with OK or ERR (or timeout). Returns list of lines."""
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


def check(name, cond, detail=""):
    print(("PASS " if cond else "FAIL ") + name + ("" if cond else "  " + str(detail)))
    if not cond:
        fails.append(name)


def send(ser, text):
    ser.write(text.encode("ascii") + b"\r\n")
    return read_reply(ser)


def within(ms, t_sent_on, t_got_on, t_sent_off, t_got_off):
    """Firmware elapsed time must lie between the host-side lower and upper bound
    (host clock, 50 ms slack for USB latency)."""
    lo = (t_sent_off - t_got_on) * 1000 - 50
    hi = (t_got_off - t_sent_on) * 1000 + 50
    return lo <= ms <= hi


def gates(ser):
    """Return {(door, res): bool on} read from status."""
    r = send(ser, "status")
    out = {}
    for line in r:
        m = re.match(r"#DOOR (\d) rear=(on|off) backup=(on|off) ", line)
        if m:
            d = int(m.group(1))
            out[(d, "rear")] = m.group(2) == "on"
            out[(d, "backup")] = m.group(3) == "on"
    return out


def only_on(ser, door, res):
    g = gates(ser)
    return len(g) == 8 and [k for k, v in g.items() if v] == [(door, res)]


def all_off(ser):
    g = gates(ser)
    return len(g) == 8 and not any(g.values())


def main():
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
    try:
        time.sleep(0.8)
        ser.read(4096)

        r = send(ser, "abort")
        check("abort with nothing running -> ERR", len(r) == 1 and r[0].startswith("ERR"), r)
        check("start: all gates off", all_off(ser))

        # each of the 8 channels: on changes the pin level shown by status, off prints GATE line
        for door in range(1, 5):
            for res in RES:
                tag = "door %d %s" % (door, res)
                t1 = time.time()
                r = send(ser, "gate %d %s on" % (door, res))
                t2 = time.time()
                check(tag + " gate on -> OK", r == ["OK"], r)
                check(tag + " status: only this gate on", only_on(ser, door, res))
                time.sleep(0.25)
                t3 = time.time()
                r = send(ser, "gate %d %s off" % (door, res))
                t4 = time.time()
                m = re.fullmatch(r"GATE,%d,%s,off,(\d+)" % (door, res), r[0]) if r else None
                check(tag + " off prints GATE line + OK", m is not None and r[-1] == "OK" and len(r) == 2, r)
                if m:
                    ms = int(m.group(1))
                    check(tag + " elapsed plausible", within(ms, t1, t2, t3, t4) and ms >= 250, (ms, t1, t2, t3, t4))
                check(tag + " status: all off", all_off(ser))

        # one gate at a time
        t1 = time.time()
        r = send(ser, "gate 2 backup on")
        t2 = time.time()
        check("second test: first gate on", r == ["OK"], r)
        for cmd in ("gate 3 rear on", "gate 2 backup on", "gate 1 rear on"):
            r = send(ser, cmd)
            check("refused while one is on: " + cmd, len(r) == 1 and r[0].startswith("ERR"), r)
        check("refused calls left only the first on", only_on(ser, 2, "backup"))
        r = send(ser, "gate 3 rear off")
        check("off of a gate that is not on -> ERR", len(r) == 1 and r[0].startswith("ERR"), r)
        check("...and the running gate is untouched", only_on(ser, 2, "backup"))

        # abort turns the raw gate off and prints the GATE line
        time.sleep(0.3)
        t3 = time.time()
        r = send(ser, "abort")
        t4 = time.time()
        m = re.fullmatch(r"GATE,2,backup,off,(\d+)", r[0]) if r else None
        check("abort prints GATE line + OK", m is not None and r[-1] == "OK" and len(r) == 2, r)
        if m:
            check("abort elapsed plausible (>= 300 ms, matches host clock)",
                  within(int(m.group(1)), t1, t2, t3, t4) and int(m.group(1)) >= 300, (m.group(1), t1, t2, t3, t4))
        check("abort: all gates off", all_off(ser))
        r = send(ser, "abort")
        check("abort again -> ERR", len(r) == 1 and r[0].startswith("ERR"), r)

        # a gate can be switched on again after abort; case-insensitive arguments
        r = send(ser, "GATE 4 BACKUP ON")
        check("case-insensitive gate on", r == ["OK"], r)
        r = send(ser, "gate 4 backup off")
        check("...and off", len(r) == 2 and r[0].startswith("GATE,4,backup,off,"), r)

        # bad arguments never switch anything
        for cmd in ("gate", "gate 1", "gate 1 rear", "gate 0 rear on", "gate 5 rear on",
                    "gate 1 front on", "gate 1 rear maybe", "gate 1 rear on now", "gate 10 rear on"):
            r = send(ser, cmd)
            check("bad args -> ERR: " + repr(cmd), len(r) == 1 and r[0].startswith("ERR"), r)
        check("bad args left all gates off", all_off(ser))

        r = send(ser, "help")
        check("help mentions gate and abort", any("gate" in x for x in r) and any("abort" in x for x in r), r)
    finally:
        # teardown: abort (OK or ERR), then all gates must read off
        try:
            ser.write(b"abort\r\n")
            read_reply(ser, 2)
            ok = all_off(ser)
            check("teardown: all gates off", ok)
        except Exception as e:  # noqa
            check("teardown", False, repr(e))
        ser.close()
    print("FAILED: %d" % len(fails) if fails else "ALL PASS")
    sys.exit(1 if fails else 0)


main()
