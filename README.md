# wM-Bus firmware for EFR32-based Z-Wave sticks and devkits

Firmware that turns a Silicon Labs EFR32 Z-Wave stick or sub-GHz development
kit (ZGM130S, EFR32xG14, EFR32xG23, EFR32xG28) into a wireless M-Bus
(EN 13757-4) receiver and transmitter for
[wmbusmeters](https://github.com/wmbusmeters/wmbusmeters). EU 868 MHz only.

## Features

- Receives C1 (frame A and B) and T1 at the same time, or S1/S1-m on its own.
  C1+T1+S1 is available as a best-effort mode that hops between frequencies
  and misses some frames.
- Transmits other-to-meter frames (C2, T2, S2) and timed responses to a
  meter's frame, within the EU duty-cycle limits, which the firmware enforces.
- Speaks its own line protocol ([docs/protocol.md](docs/protocol.md)), or
  emulates a CUL stick so that a stock wmbusmeters can use it.
- Flashes over USB with the same tools as Z-Wave firmware, and can be flashed
  back to Z-Wave the same way. The stick's Z-Wave NVM is never touched.

## Currently supported hardware

| Board | Hardware | Status |
|---|---|---|
| [`slusb001`](https://www.silabs.com/development-tools/wireless/z-wave/efr32zg14-usb-7-z-wave-700-stick-bridge-module) ($21) | Silicon Labs UZB-7 (SLUSB001A / SLUSB7000A), EFR32ZG14 | Tested |
| `brd4202a` | ZGM130S radio board on a Silicon Labs WSTK | Tested |
| `brd2705a` ($34) | xG28 Explorer Kit (xG28-EK2705A) | Tested |
| `brd2600a` ($88) | EFR32FG23 Dev Kit (FG23-DK2600A) | Tested; may need a [Secure Engine upgrade](docs/flashing.md#secure-engine-firmware-on-the-brd2600a) |

Other Z-Wave 700 sticks built on the UZB-7 design and signing keys may work
with the `slusb001` image. To add a board, see [boards/README.md](boards/README.md).

ZGM230S modules (Z-Wave 800: `brd4205b`, `brd2603a`) are building, but the radio library
blocks usage of any other radio protocol than Z-Wave on these modules.
ZGM130S does not appear to have this lock.

## Getting started

1. **Back up the stick's Z-Wave NVM** if you think you may need to restore the
   network it was part of at some point. The firmware doesn't touch the NVM, but a
   backup is cheap.
2. Download the GBL for your stick from the [releases page](https://github.com/stevew817/efr32-wmbusmeters-firmware/releases), or
   [build it locally](DEVELOPMENT.md). Development kits flash
   directly with an S37 file through Simplicity Commander; the Series 2 kits
   (`brd2705a`, `brd2600a`) take the `-with-bootloader.s37` first, and GBLs over
   USB after that ([docs/flashing.md](docs/flashing.md#series-2-development-kits)).
3. For SLUSB001A / SLUSB7000A / UZB-7 and variants, if still running the stock
   bootloader, grab the bootloader update from [Aeotec](https://aeotec.freshdesk.com/support/solutions/articles/6000269364-how-to-downgrade-z-stick-7-with-zwavejs-ui)
   and apply it (same instructions as step 4, but with the bootloader .gbl file).
4. Flash it like a Z-Wave firmware update:
   ```bash
   npx @zwave-js/flash /dev/ttyUSB0 wmbus_efr32.gbl
   ```
   zwave-js leaves the stick in its bootloader. Replug it, or run
   `scripts/uart_flash.py /dev/ttyUSB0 run`.
5. Check that it answers:
   ```bash
   scripts/uart_flash.py /dev/ttyUSB0 probe
   ```

[docs/flashing.md](docs/flashing.md) covers bootloader quirks, the
`APP_VERSION` check on stock UZB-7 bootloaders, recovery, and going back to
Z-Wave.

## Using it with wmbusmeters

With a wmbusmeters build that has the `efr32` driver
([pending upstream](https://github.com/stevew817/wmbusmeters/tree/efr32)),
the stick is found by `auto`, or named explicitly:

```ini
device=/dev/serial/by-id/usb-Silicon_Labs_CP2102N_…-port0:efr32:c1,t1
```

Link modes are any combination of `c1`, `t1` and `s1`. S1 together with C1/T1
hops between frequencies and misses frames.

### Sending messages from wmbusmeters
To send a telegram, give the device an alias and the frame from the C field on,
without L and CRCs. `c2` (frame B), `t2` and `s2` go to a meter; `c1`, `t1` and
`s1m` send as a meter, for testing:

```bash
wmbusmeters OUT=/dev/ttyUSB0:efr32:c1,t1 send:c2:wmbus_c_field:OUT:40FFFF785634120107
```

It goes out at once, not timed to a meter's response window.

### Using the CUL compatibility mode
With a stock wmbusmeters, send `COMPAT=CUL` to the stick first (it doesn't
survive a reset), then use `device=…:cul:c1` (C1 and T1) or `…:cul:s1`. See
[docs/protocol.md](docs/protocol.md#cul-compatibility).

## Documentation

| Document | For |
|---|---|
| [docs/protocol.md](docs/protocol.md) | The serial protocol: commands, frame lines, TX, CUL mode |
| [docs/flashing.md](docs/flashing.md) | Flashing, recovery, and returning to Z-Wave |
| [docs/design.md](docs/design.md) | How the receiver and transmitter work, and measured performance |
| [DEVELOPMENT.md](DEVELOPMENT.md) | Building, testing, repository layout |
| [boards/README.md](boards/README.md) | The board layer and adding a board |
