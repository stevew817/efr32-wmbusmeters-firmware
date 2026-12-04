#!/usr/bin/env python3
"""Tests scripts/uart_flash.py against a fake stick on a pty: our firmware's
BOOTLOADER command, then the Gecko UART XMODEM bootloader (menu strings and
state machine as in Gecko SDK 4.4.6
platform/bootloader/communication/xmodem-uart/btl_comm_xmodem_common.c).
The escape hatch needs real modem lines, so a pty can only check that the
script refuses cleanly.

Run: python3 tests/test_uart_flash.py
AI-assisted: written with Claude Code.
"""
import os
import random
import struct
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "..", "scripts", "uart_flash.py")
sys.path.insert(0, os.path.join(HERE, "..", "scripts"))
from uart_flash import crc16_xmodem  # noqa: E402

MENU = b"\r\nGecko Bootloader v1.12.0\r\n1. upload gbl\r\n2. run\r\n3. ebl info\r\nBL > "


class FakeStick(threading.Thread):
    """mode 'app' answers ID? and BOOTLOADER; 'bootloader' runs the menu."""

    def __init__(self, fd, mode="app", reject_code=None, app_alive=True):
        super().__init__(daemon=True)
        self.fd, self.mode, self.reject_code, self.app_alive = fd, mode, reject_code, app_alive
        self.received = b""
        self.ran = False
        self.buf = b""
        self.stop = False

    def byte(self, timeout=5.0):
        end = time.monotonic() + timeout
        while not self.buf:
            if self.stop or time.monotonic() > end:
                return None
            try:
                self.buf += os.read(self.fd, 4096)
            except (BlockingIOError, OSError):
                time.sleep(0.005)
        b, self.buf = self.buf[0], self.buf[1:]
        return b

    def run(self):
        os.set_blocking(self.fd, False)
        line = b""
        while not self.stop:
            b = self.byte(0.2)
            if b is None:
                continue
            if self.mode == "app":
                if not self.app_alive:
                    continue
                self.raw = (getattr(self, "raw", b"") + bytes([b]))[-5:]
                if self.raw == b"\x01\x03\x00\x27\xdb":  # Z-Wave enter-bootloader (zwave_btl.h)
                    os.write(self.fd, b"\x06")
                    time.sleep(0.1)
                    self.mode = "bootloader"
                    self.buf = b""
                    line = b""
                    continue
                if b == 0x0A:
                    if line == b"ID?":
                        os.write(self.fd, b"ID:wmbus-efr32:2:test:slusb001:zg14:0011223344556677\n")
                    elif line == b"BOOTLOADER":
                        os.write(self.fd, b"OK\n")
                        time.sleep(0.1)
                        self.mode = "bootloader"  # the bootloader prints nothing until it gets a byte
                    line = b""
                else:
                    line += bytes([b])
            elif b == ord("1"):
                self.upload()
            elif b == ord("2"):
                self.ran = True
                self.mode = "app"
            else:
                os.write(self.fd, MENU)

    def upload(self):
        os.write(self.fd, b"\r\nbegin upload\r\n\x00")
        os.write(self.fd, b"C")
        expect = 1
        while True:
            h = self.byte()
            if h == 0x04:  # EOT
                os.write(self.fd, b"\x06\r\nSerial upload complete\r\n\x00" + MENU)
                return
            if h != 0x01:
                continue
            rest = bytes(self.byte() for _ in range(132))
            n, inv, data, crc = rest[0], rest[1], rest[2:130], struct.unpack(">H", rest[130:])[0]
            if n != expect & 0xFF or inv != 0xFF - n or crc != crc16_xmodem(data):
                os.write(self.fd, b"\x15")
                continue
            if self.reject_code and expect == 3:
                os.write(self.fd, b"\x18\r\nSerial upload aborted\r\n\x00\r\nfile error 0x"
                         + b"%02X\r\n" % self.reject_code + MENU)
                return
            self.received += data
            expect += 1
            os.write(self.fd, b"\x06")


def run(args, stick, timeout=60):
    master, slave = os.openpty()
    stick.fd = master
    stick.start()
    try:
        p = subprocess.run([sys.executable, SCRIPT, os.ttyname(slave)] + args,
                           capture_output=True, text=True, timeout=timeout)
    finally:
        time.sleep(0.5)  # let the fake read what the script sent last
        stick.stop = True
        stick.join()
        os.close(slave)
        os.close(master)
    return p


failures = 0


def check(name, ok, detail=""):
    global failures
    print(f"{'ok  ' if ok else 'FAIL'} {name}{'' if ok else ': ' + detail}")
    failures += not ok


def main():
    tmp = os.environ.get("TMPDIR", "/tmp")
    gbl = struct.pack("<II", 0x03A617EB, 8) + struct.pack("<II", 0x03000000, 0x101) \
        + bytes(random.Random(1).randrange(256) for _ in range(5000))
    path = os.path.join(tmp, "test_uart_flash.gbl")
    open(path, "wb").write(gbl)

    s = FakeStick(None)
    p = run(["probe"], s)
    check("probe finds the firmware", p.stdout.strip() == "firmware", p.stdout + p.stderr)

    s = FakeStick(None, mode="bootloader")
    p = run(["probe"], s)
    check("probe finds the bootloader", p.stdout.strip() == "bootloader", p.stdout + p.stderr)

    s = FakeStick(None)
    p = run(["flash", path, "--via", "command"], s)
    pad = (-len(gbl)) % 128
    check("flash via BOOTLOADER: exit 0", p.returncode == 0, p.stderr)
    check("flash: bytes received == GBL + 0x1A padding", s.received == gbl + b"\x1a" * pad,
          f"{len(s.received)} vs {len(gbl) + pad}")
    check("flash: application started", s.ran)

    s = FakeStick(None)
    p = run(["bootloader", "--via", "zwave", "--timeout", "5"], s)
    check("bootloader via the Z-Wave 0x27 frame", p.returncode == 0 and "Z-Wave Serial API" in p.stderr,
          p.stderr)

    s = FakeStick(None, mode="bootloader", reject_code=0x45)
    p = run(["flash", path], s)
    check("refused signature: nonzero exit", p.returncode != 0)
    check("refused signature: explained", "0x45" in p.stderr and "signature" in p.stderr, p.stderr)

    s = FakeStick(None, app_alive=False)
    p = run(["bootloader", "--via", "auto", "--timeout", "2"], s)
    check("hung firmware on a pty: hatch refused cleanly",
          p.returncode != 0 and "RTS/DTR" in p.stderr, p.stderr)

    os.remove(path)
    print("ok (0 failures)" if not failures else f"{failures} failure(s)")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
