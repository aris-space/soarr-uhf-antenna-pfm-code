"""Serial verification that the CSV header is printed once per boot (review fix 1). Needs pyserial,
the debug probe (openocd resets the board) and the board on COM16.
Usage: python -I tests/serial/header_test.py [COM16]
Nothing here switches a gate (the bench supply stays off anyway). The plan says the CLI "prints the
# banner and the CSV header once": the banner comes with every USB connection, the header only with
the first connection after a boot, so a log that spans several connections has one header.
Steps: reset the board, connect -> banner + header (in that order, nothing else but # lines);
disconnect, reconnect twice -> banner but no header. Every wait has a hard timeout; teardown sends
abort + status. COM15 is the debug probe and is never opened."""
import os
import subprocess
import sys
import time
import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM16"
if PORT.upper() == "COM15":
    sys.exit("COM15 is the debug probe, refusing")

HEADER = "run,door,res,I_mA,Vres_mV,P_mW,t_cut_ms,E_mJ,outcome,note"
OPENOCD = os.path.expanduser("~/.pico-sdk/openocd/0.12.0+dev")
fails = []


def check(name, cond, detail=""):
    print(("PASS " if cond else "FAIL ") + name + ("" if cond else "  " + str(detail)))
    if not cond:
        fails.append(name)


def reset_board():
    cmd = [OPENOCD + "/openocd.exe", "-s", OPENOCD + "/scripts", "-f", "interface/cmsis-dap.cfg",
           "-f", "target/rp2350.cfg", "-c", "adapter speed 5000", "-c", "init", "-c", "reset run",
           "-c", "exit"]
    return subprocess.run(cmd, capture_output=True, text=True, timeout=30)


def open_port(timeout=25):
    end = time.time() + timeout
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


def banner_and_header(lines):
    bi = [i for i, l in enumerate(lines) if l.startswith("# burn-rig")]
    hi = [i for i, l in enumerate(lines) if l == HEADER]
    return bi, hi


def main():
    r = reset_board()
    if r.returncode != 0:
        sys.exit("openocd reset failed: " + r.stderr[-300:])
    ser = open_port()
    try:
        lines = read_lines(ser, 3.0)
        bi, hi = banner_and_header(lines)
        check("boot connection: banner once", len(bi) == 1, lines)
        check("boot connection: header once, after the banner, only # lines between",
              len(hi) == 1 and bool(bi) and hi[0] > bi[0] and all(l.startswith("#") for l in lines[bi[0]:hi[0]]), lines)
        check("boot connection: nothing but # lines and the header",
              all(l.startswith("#") or l == HEADER for l in lines), lines)
        ser.close()

        for n in (2, 3):
            time.sleep(1.5)     # the CLI polls for DTR every 250 ms and must see the disconnect
            ser = open_port()
            lines = read_lines(ser, 2.5)
            bi, hi = banner_and_header(lines)
            check("connection %d: banner again" % n, len(bi) == 1, lines)
            check("connection %d: no second header" % n, len(hi) == 0, lines)
            check("connection %d: only # lines" % n, all(l.startswith("#") for l in lines), lines)
            if n == 2:
                ser.close()
    finally:
        try:
            ser.write(b"abort\r\n")
            read_lines(ser, 1.0)
            ser.write(b"status\r\n")
            ok = [l for l in read_lines(ser, 1.5) if l.startswith("OK")]
            check("teardown: status answers OK", bool(ok))
        except Exception as e:  # noqa
            check("teardown", False, repr(e))
        ser.close()
    print("FAILED: %d" % len(fails) if fails else "ALL PASS")
    sys.exit(1 if fails else 0)


main()
