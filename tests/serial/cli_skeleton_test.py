"""Serial verification of the CLI skeleton (ticket 1). Needs pyserial and the board on COM16.
Usage: python -I tests/serial/cli_skeleton_test.py [COM16]
Bench supply must be off (nothing here switches a gate, but the protocol says so).
Every case has a hard timeout; teardown always sends abort + status and requires all gates off.
Never use the debug probe port (COM15)."""
import sys
import time
import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM16"
if PORT.upper() == "COM15":
    sys.exit("COM15 is the debug probe, refusing")

fails = []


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


def send(ser, data):
    ser.write(data)
    return read_reply(ser)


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
        banner = ser.read(4096).decode("ascii", "replace")
        check("banner starts with #", banner.lstrip().startswith("#") and "input path" in banner, banner)

        r = send(ser, b"help\r\n")
        check("help lists commands", r[-1] == "OK" and any("status" in x for x in r) and
              all(x.startswith(("#", "OK")) for x in r), r)

        r = send(ser, b"status\r\n")
        check("status 8 gates off", r[-1] == "OK" and sum(x.count("=off") for x in r) == 8
              and not any("=on" in x for x in r), r)
        check("status 4 switches stowed", sum(x.count("switch=stowed") for x in r) == 4, r)
        check("status meta/run", "#META none" in r and "#RUN 0" in r, r)

        # terminators
        for name, term in (("CR", b"\r"), ("LF", b"\n"), ("CRLF", b"\r\n")):
            r = send(ser, b"status" + term)
            check("terminator " + name, r[-1] == "OK", r)
        # CRLF is one line end: nothing extra may come back
        send(ser, b"help\r\n")
        extra = ser.read(256)
        check("CRLF gives no phantom reply", extra == b"", extra)

        # case-insensitive
        r = send(ser, b"STaTuS\r\n")
        check("case-insensitive", r[-1] == "OK", r)

        # backspace (BS and DEL)
        r = send(ser, b"statux\x08s\r\n")
        check("backspace BS", r[-1] == "OK" and any("#DOOR" in x for x in r), r)
        r = send(ser, b"statux\x7fs\r\n")
        check("backspace DEL", r[-1] == "OK" and any("#DOOR" in x for x in r), r)

        # unknown
        r = send(ser, b"frobnicate 1 2\r\n")
        check("unknown command", len(r) == 1 and r[0].startswith("ERR"), r)

        # blank line: no reply
        ser.write(b"\r\n   \r\n")
        time.sleep(0.3)
        check("blank lines silent", ser.read(256) == b"")

        # overlong line (200 chars), then still alive, in one write and in pieces
        r = send(ser, b"x" * 200 + b"\r\n")
        check("overlong line", r == ["ERR line too long"], r)
        r = send(ser, b"status\r\n")
        check("alive after overlong", r[-1] == "OK", r)
        ser.write(b"y" * 100)
        time.sleep(0.1)
        ser.write(b"y" * 100 + b"\r\n")
        r = read_reply(ser)
        check("overlong line in pieces", r == ["ERR line too long"], r)
        r = send(ser, b"x" * 127 + b"\r\n")
        check("127 chars is the longest ok line (unknown cmd)", len(r) == 1 and r[0].startswith("ERR unknown"), r)
        r = send(ser, b"x" * 128 + b"\r\n")
        check("128 chars too long", r == ["ERR line too long"], r)

        # burst: many commands in one write, each must be answered (RX fully drained)
        ser.write(b"status\r\n" * 5)
        got = 0
        end = time.time() + 5
        buf = b""
        while time.time() < end and got < 5:
            buf += ser.read(512)
            got = buf.count(b"OK")
        check("burst of 5 status", got == 5, got)

        # uptime monotonic via 64-bit helper
        def uptime():
            r = send(ser, b"status\r\n")
            return int([x for x in r if x.startswith("#UPTIME_US")][0].split()[1])
        a = uptime()
        time.sleep(0.5)
        b = uptime()
        check("uptime advances ~0.5 s", 400000 < b - a < 1000000, (a, b))
    finally:
        # teardown: abort (ERR expected, nothing running yet), then all gates must read off
        try:
            ser.write(b"abort\r\n")
            read_reply(ser, 2)
            r = send(ser, b"status\r\n")
            ok = r[-1] == "OK" and sum(x.count("=off") for x in r) == 8
            check("teardown: all gates off", ok, r)
        except Exception as e:  # noqa
            check("teardown", False, repr(e))
        ser.close()
    print("FAILED: %d" % len(fails) if fails else "ALL PASS")
    sys.exit(1 if fails else 0)


main()
