#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Get a wmbus-efr32 stick into its Gecko bootloader and flash a GBL over the
UART, with nothing but the Python standard library (Linux).

  uart_flash.py PORT probe
  uart_flash.py PORT bootloader [--via auto|command|hatch] [--timeout S]
  uart_flash.py PORT flash IMAGE.gbl [--via ...] [--timeout S] [--no-run]
  uart_flash.py PORT run

probe       Says what answers on PORT: our firmware (its ID: line), the Gecko
            bootloader's menu, or nothing.
bootloader  Gets into the bootloader and stops at its menu.
flash       Gets into the bootloader (unless it is there already), sends the
            GBL with XMODEM-CRC, and, unless --no-run, starts the new image.
run         From the bootloader menu, starts the application.

How it gets into the bootloader (--via):
  command  Sends BOOTLOADER, which every image of ours answers with OK and a
           reboot. Needs a firmware whose command loop works at --baud.
  hatch    The escape hatch (common/rescue.h): holds RTS asserted and DTR
           not asserted until the bootloader menu appears or --timeout runs
           out. A running firmware sees it in its main loop within about a
           second. A hung one is reset by its watchdog (about 4 s), and the
           check at the top of main() sees it. Only on boards that define
           BOARD_RESCUE_PINS (slusb001: RTS = PB11, DTR = PC11).
  zwave    The Z-Wave Serial API's enter-bootloader request (function 0x27,
           as zwave-js sends it). The stock Z-Wave firmware and our images
           (common/zwave_btl.h) both ACK it and reboot.
  auto     (default) command, then zwave, then the hatch.

The bootloader's own errors are spelled out: "file error 0x45" is a
signature the bootloader's key doesn't verify (try the GBL signed with the
other key set), 0x50 a missing or wrong key.

AI-assisted: written with Claude Code.
"""
import argparse
import fcntl
import os
import select
import struct
import sys
import termios
import time

SOH, EOT, ACK, NAK, CAN = 0x01, 0x04, 0x06, 0x15, 0x18
CRC_REQUEST = ord("C")
BLOCK = 128
MENU_PROMPT = b"BL > "

BAUDS = {9600: termios.B9600, 19200: termios.B19200, 38400: termios.B38400,
         57600: termios.B57600, 115200: termios.B115200, 230400: termios.B230400}

BOOTLOADER_ERRORS = {
    0x21: "XMODEM: no SOH", 0x22: "XMODEM: bad packet number", 0x23: "XMODEM: CRC low byte",
    0x24: "XMODEM: CRC high byte", 0x25: "XMODEM: packet sequence", 0x27: "XMODEM: duplicate packet",
    0x41: "GBL header (version) not accepted", 0x43: "GBL CRC-32 wrong",
    0x44: "unknown GBL tag (with an encrypted GBL: probably the wrong encryption key)", 0x45: "signature does not verify (wrong key set, or unsigned GBL)",
    0x4F: "GBL type or layout not accepted (e.g. unencrypted where encryption is required)",
    0x50: "key error (wrong or missing key)",
    0x18: "parser error without its own code; at block 1 usually the application refused: "
          "its version must be above the installed one's and its product ID the same "
          "(bump APP_VERSION in board.conf)",
}


class Port:
    def __init__(self, path: str, baud: int):
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        attrs = termios.tcgetattr(self.fd)
        attrs[0] = 0                                   # iflag: raw
        attrs[1] = 0                                   # oflag: raw
        attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL | termios.HUPCL
        attrs[3] = 0                                   # lflag: raw
        attrs[4] = attrs[5] = BAUDS[baud]
        attrs[6][termios.VMIN] = 0
        attrs[6][termios.VTIME] = 0
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        termios.tcflush(self.fd, termios.TCIOFLUSH)
        self.buf = b""

    def close(self):
        os.close(self.fd)

    def write(self, data: bytes):
        view = memoryview(data)
        while view:
            select.select([], [self.fd], [], 1.0)
            try:
                n = os.write(self.fd, view)
            except BlockingIOError:
                continue
            view = view[n:]
        termios.tcdrain(self.fd)

    def read(self, timeout: float) -> bytes:
        """Whatever arrives within `timeout` (at least one select)."""
        r, _, _ = select.select([self.fd], [], [], timeout)
        if not r:
            return b""
        try:
            return os.read(self.fd, 4096)
        except BlockingIOError:
            return b""

    def read_byte(self, timeout: float):
        end = time.monotonic() + timeout
        while not self.buf:
            left = end - time.monotonic()
            if left <= 0:
                return None
            self.buf += self.read(left)
        b, self.buf = self.buf[0], self.buf[1:]
        return b

    def read_until(self, token: bytes, timeout: float) -> bytes:
        """Text up to and including `token`, or b"" on timeout (what was read
        stays buffered)."""
        end = time.monotonic() + timeout
        while token not in self.buf:
            left = end - time.monotonic()
            if left <= 0:
                return b""
            self.buf += self.read(min(left, 0.2))
        i = self.buf.index(token) + len(token)
        out, self.buf = self.buf[:i], self.buf[i:]
        return out

    def drain_input(self, quiet: float = 0.2) -> bytes:
        got = self.buf
        self.buf = b""
        while True:
            chunk = self.read(quiet)
            if not chunk:
                return got
            got += chunk

    # Modem lines. Asserted RTS/DTR = the CP2102N drives the pin low.
    def modem(self, rts: bool, dtr: bool):
        for bit, on in ((termios.TIOCM_DTR, dtr), (termios.TIOCM_RTS, rts)):
            req = termios.TIOCMBIS if on else termios.TIOCMBIC
            fcntl.ioctl(self.fd, req, struct.pack("I", bit))


def log(msg: str):
    print(msg, file=sys.stderr, flush=True)


def in_bootloader(port: Port, timeout: float = 1.5) -> bool:
    """Any byte other than 1/2/3 makes the bootloader print its menu."""
    port.drain_input(0.05)
    port.write(b"\n")
    menu = port.read_until(MENU_PROMPT, timeout)
    for line in menu.decode(errors="replace").splitlines():
        if "Bootloader v" in line:
            log(line.strip())
    return bool(menu)


def probe(port: Port) -> str:
    if in_bootloader(port):
        return "bootloader"
    port.drain_input(0.05)
    port.write(b"\nID?\n")
    line = port.read_until(b"\n", 1.5)
    while line and not line.startswith(b"ID:"):
        line = port.read_until(b"\n", 1.0)
    if line:
        log(line.decode(errors="replace").strip())
        return "firmware"
    return "nothing"


def via_command(port: Port, timeout: float) -> bool:
    port.drain_input(0.05)
    port.write(b"\nBOOTLOADER\n")
    end = time.monotonic() + 2.0
    reply = b""
    while time.monotonic() < end and b"OK\n" not in reply and b"ERR:" not in reply:
        reply += port.read(0.2)
    if b"ERR:NO_UART_BOOTLOADER" in reply:
        log("firmware says its bootloader can't take images over the UART")
        return False
    if b"OK\n" not in reply:
        log("no OK to BOOTLOADER")
        return False
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if in_bootloader(port, 0.5):
            return True
    return False


def via_hatch(port: Port, timeout: float) -> bool:
    try:
        port.modem(rts=True, dtr=False)
    except OSError as e:
        log(f"can't set RTS/DTR on this port ({e}); the hatch needs a real USB-UART bridge")
        return False
    log(f"hatch set (RTS on, DTR off), waiting up to {timeout:.0f} s for the bootloader")
    try:
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if in_bootloader(port, 0.5):
                return True
        return False
    finally:
        port.modem(rts=True, dtr=True)  # back to the ordinary open state


def via_zwave(port: Port, timeout: float) -> bool:
    """Z-Wave Serial API: SOF, length 3, REQ, FUNC 0x27 (enter bootloader),
    checksum. The stick ACKs and reboots into the Gecko bootloader without
    a response frame."""
    port.drain_input(0.05)
    port.write(bytes([0x15]))  # NAK: resynchronise the Serial API, as hosts do
    time.sleep(0.1)
    port.drain_input(0.05)
    port.write(bytes([0x01, 0x03, 0x00, 0x27, 0xDB]))
    if port.read_byte(1.0) != ACK:
        # Our images also reboot on the lone NAK above (zwave_btl.h, for
        # @zwave-js/flash), possibly before the frame arrives: no ACK then,
        # but the bootloader menu still comes.
        log("no ACK to the Z-Wave enter-bootloader request; looking for the bootloader anyway")
    time.sleep(0.5)
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if in_bootloader(port, 0.5):
            return True
    return False


def enter(port: Port, via: str, timeout: float) -> None:
    if in_bootloader(port):
        log("already in the bootloader")
        return
    if via in ("auto", "command") and via_command(port, timeout):
        log("in the bootloader (BOOTLOADER command)")
        return
    if via in ("auto", "zwave") and via_zwave(port, timeout if via == "zwave" else 5.0):
        log("in the bootloader (Z-Wave Serial API)")
        return
    if via in ("auto", "hatch") and via_hatch(port, timeout):
        log("in the bootloader (escape hatch)")
        return
    raise SystemExit("could not get into the bootloader")


def crc16_xmodem(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else crc << 1
            crc &= 0xFFFF
    return crc


def bootloader_result(port: Port) -> str:
    text = port.read_until(MENU_PROMPT, 5.0) or port.drain_input()
    # The bootloader sends its strings with their NUL terminators.
    t = text.replace(b"\x00", b"").decode(errors="replace")
    for word in ("file error 0x", "block error 0x"):
        if word in t:
            code = int(t.split(word, 1)[1][:2], 16)
            return f"{word}{code:02X}: {BOOTLOADER_ERRORS.get(code, 'unknown')}"
    if "Serial upload complete" in t:
        return "complete"
    return t.strip() or "no answer"


def xmodem_send(port: Port, data: bytes) -> None:
    port.drain_input(0.05)
    port.write(b"1")
    if not port.read_until(b"begin upload", 3.0):
        raise SystemExit("bootloader didn't start the upload")
    # Wait for the receiver's 'C' (it sends one per second for 60 s).
    end = time.monotonic() + 10
    while True:
        b = port.read_byte(max(0.0, end - time.monotonic()))
        if b == CRC_REQUEST:
            break
        if b is None:
            raise SystemExit("no XMODEM-CRC request ('C') from the bootloader")
    port.drain_input(0.05)

    if len(data) % BLOCK:
        data += b"\x1a" * (BLOCK - len(data) % BLOCK)  # past END: the parser ignores it
    blocks = len(data) // BLOCK
    for i in range(blocks):
        chunk = data[i * BLOCK:(i + 1) * BLOCK]
        n = (i + 1) & 0xFF
        packet = bytes([SOH, n, 0xFF - n]) + chunk + struct.pack(">H", crc16_xmodem(chunk))
        for attempt in range(10):
            port.write(packet)
            r = port.read_byte(5.0)
            if r == ACK:
                break
            if r == CAN:
                raise SystemExit(f"bootloader cancelled at block {i + 1}/{blocks}: {bootloader_result(port)}")
        else:
            raise SystemExit(f"block {i + 1}/{blocks}: no ACK after 10 tries")
        if (i + 1) % 64 == 0 or i + 1 == blocks:
            print(f"\r  {i + 1}/{blocks} blocks", end="", file=sys.stderr, flush=True)
    print(file=sys.stderr)
    port.write(bytes([EOT]))
    r = port.read_byte(5.0)
    result = bootloader_result(port)
    if r != ACK or result != "complete":
        raise SystemExit(f"upload not accepted: {result}")


def main(argv=None) -> None:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("port")
    ap.add_argument("--baud", type=int, default=115200, choices=sorted(BAUDS))
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("probe")
    for name in ("bootloader", "flash"):
        p = sub.add_parser(name)
        if name == "flash":
            p.add_argument("image")
            p.add_argument("--no-run", action="store_true", help="stay in the bootloader afterwards")
        p.add_argument("--via", choices=("auto", "command", "hatch", "zwave"), default="auto")
        p.add_argument("--timeout", type=float, default=15.0,
                       help="seconds to wait for the bootloader (default 15)")
    sub.add_parser("run")
    args = ap.parse_args(argv)

    image = None
    if args.cmd == "flash":
        image = open(args.image, "rb").read()
        if image[:4] != struct.pack("<I", 0x03A617EB):
            raise SystemExit(f"{args.image} is not a GBL")
        gbl_type = struct.unpack_from("<I", image, 12)[0]
        log(f"{args.image}: {len(image)} bytes, "
            f"{'encrypted' if gbl_type & 1 else 'not encrypted'}, {'signed' if gbl_type & 0x100 else 'unsigned'}")

    port = Port(args.port, args.baud)
    try:
        if args.cmd == "probe":
            print(probe(port))
        elif args.cmd == "run":
            if not in_bootloader(port):
                raise SystemExit("not in the bootloader")
            port.write(b"2")
            log("started the application")
        else:
            enter(port, args.via, args.timeout)
            if args.cmd == "flash":
                xmodem_send(port, image)
                log("upload complete")
                if not args.no_run:
                    port.write(b"2")
                    log("started the application")
    finally:
        port.close()


if __name__ == "__main__":
    main(sys.argv[1:])
