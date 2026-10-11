"""Serial verification that no ABORT line is lost or mislabelled when `abort` and the next
`burn` follow each other back to back (review fix 4). Needs pyserial and the board on COM16.
Usage: python -I tests/serial/abort_burst_test.py [COM16]
!! The bench supply MUST be off or disconnected: this test switches a gate on. !!
No switch is wired: the pull-up reads "stowed", so every burn runs until `abort`.
Each round sends meta/burn/abort twice in ONE write, so the second burn is requested while the
burn task may not have printed the first ABORT line yet. The rule: a burn is either refused
(ERR, nothing consumed) or accepted (OK), and every accepted burn gets exactly one ABORT CSV line
with its own run number and its own meta note, in order. Every wait has a hard timeout; teardown
always sends abort + status. COM15 is the debug probe and is never opened."""
import re
import sys
import time
import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM16"
if PORT.upper() == "COM15":
    sys.exit("COM15 is the debug probe, refusing")

ROUNDS = 5
CSV_RE = re.compile(r"^(\d+),(\d),(rear|backup),[^,]*,[^,]*,[^,]*,[^,]*,[^,]*,(CUT|ABORT),\"(.*)\"$")
fails = []


def check(name, cond, detail=""):
    print(("PASS " if cond else "FAIL ") + name + ("" if cond else "  " + str(detail)))
    if not cond:
        fails.append(name)


def open_port():
    end = time.time() + 15
    while time.time() < end:
        try:
            ser = serial.Serial(PORT, 115200, timeout=0.2, write_timeout=2)
            ser.dtr = True
            return ser
        except serial.SerialException:
            time.sleep(0.3)
    sys.exit("cannot open " + PORT)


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


def run_counter(ser):
    ser.write(b"status\r\n")
    for l in read_lines(ser, 1.0):
        if l.startswith("#RUN "):
            return int(l.split()[1])
    return -1


def main():
    ser = open_port()
    try:
        read_lines(ser, 1.5)        # banner (+ header after a boot)
        for rnd in range(ROUNDS):
            run0 = run_counter(ser)
            tag = "r%d" % rnd
            ser.write(("meta 204 2450 %sA\r\nburn 1 rear\r\nabort\r\n"
                       "meta 204 2450 %sB\r\nburn 1 rear\r\nabort\r\n" % (tag, tag)).encode())
            lines = read_lines(ser, 2.5)
            replies = [l for l in lines if l.startswith(("OK", "ERR"))]
            csv = [CSV_RE.match(l) for l in lines]
            csv = [m for m in csv if m]
            check("round %d: 6 replies" % rnd, len(replies) == 6, lines)
            if len(replies) != 6:
                continue
            accepted = [(replies[1].startswith("OK"), "A"), (replies[4].startswith("OK"), "B")]
            want = [n for ok, n in accepted if ok]
            check("round %d: first burn accepted" % rnd, accepted[0][0], replies)
            got = [(m.group(1), m.group(4), m.group(5)) for m in csv]
            check("round %d: one ABORT line per accepted burn" % rnd,
                  len(got) == len(want) and all(g[1] == "ABORT" for g in got), (lines, replies))
            check("round %d: lines carry their own note, in order" % rnd,
                  [g[2] for g in got] == [tag + n for n in want], got)
            runs = [int(g[0]) for g in got]
            check("round %d: consecutive run numbers" % rnd,
                  runs == list(range(run0 + 1, run0 + 1 + len(want))), (runs, run0))
            check("round %d: run counter counts accepted burns" % rnd, run_counter(ser) == run0 + len(want))
            if not accepted[1][0]:
                print("note round %d: second burn refused (%s), meta B stays pending" % (rnd, replies[4]))
            time.sleep(0.3)
    finally:
        try:
            ser.write(b"abort\r\n")
            read_lines(ser, 1.0)
            ser.write(b"status\r\n")
            r = read_lines(ser, 1.5)
            ok = any(l.startswith("OK") for l in r) and sum(l.count("=off") for l in r) == 8
            check("teardown: all gates off", ok, r)
        except Exception as e:  # noqa
            check("teardown", False, repr(e))
        ser.close()
    print("FAILED: %d" % len(fails) if fails else "ALL PASS")
    sys.exit(1 if fails else 0)


main()
