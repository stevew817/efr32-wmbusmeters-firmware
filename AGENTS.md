# efr32-wmbusmeters-firmware

Firmware that turns Silicon Labs EFR32 SubGHz devices (Z-Wave and devkits) into a wireless M-Bus (EN 13757-4) receiver, feeding telegrams over UART to the wmbusmeters daemon, and transmitting other-to-meter frames. EU 868 MHz only.

Read `docs/design.md` before making design changes; `docs/protocol.md` is the protocol reference, `docs/flashing.md` covers bootloaders and recovery. Development history (phase notes, feasibility study, test logs) is in the gitignored `local/history/`; it is not part of the release.

## Origins
- The C1+T1 receiver is a port of `stevew817/wmbus_sniffer_mode_ct_efr32xg23` (xG23): custom NRZ PHY (sync 0x543D), software 3-of-6 and frame A/B handling. Our port adds CRC checking.
- The host driver `src/wmbus_efr32.cc` lives on the `efr32` branch of `stevew817/wmbusmeters` (rewritten on current upstream from the 2022 `dongle/efr32` branch), pending upstream. Don't vendor either repository into this one; check out wmbusmeters elsewhere. `local/wmbusmeters-dev/wmbusmeters.sh` (gitignored, may be absent) builds and runs a checkout (`WMBUSMETERS_SRC`) in a container.

## Targets
| Board | Chip | SDID | CTUNE source | Notes |
|---|---|---|---|---|
| `cube2v0` (primary) | ZGM130S037HGN (xG13 die, 512k/64k) | 89 | DEVINFO (module factory cal) | Not yet tested on hardware |
| `slusb001` (UZB-7) | EFR32ZG14P231F256GM32 (256k/32k) | 95 | Manufacturing token in userdata page | Dual-market SAW filter switches: SAW_SEL1 PB14 high, SAW_SEL2 PB15 low selects the EU (868 MHz) SAW, set before RAIL_Init (`BOARD_RF_PATH_PINS`, from the UZB-7 schematic SCH14495-1) |
| `brd2603a`, `brd4205b` | ZGM230SB27HGN (xG23 die, 512k/64k) | 210 | DEVINFO | Don't work: RAIL accepts only signed (Z-Wave) PHYs on ZGM230S; not released |
| `brd2705a` | EFR32ZG28B312F1024IM48 (1M/256k) | 235 | Manufacturing token (blank on the tested kit) | Series 2 kit, RX and TX tested |
| `brd2600a` | EFR32FG23B010F512IM48 (512k/64k) | 210 | Manufacturing token (blank on the tested kit) | Series 2 kit, RX and TX tested; with SE firmware 2.0.2 it went silent after a soft reset, fixed by upgrading to 2.2.6 (`docs/flashing.md`) |

Series 2 boards set `SERIES=2` and `BOOTLOADER`: the bootloader lives in main flash (0x08000000), the app at 0x08006000, and the build also makes `NAME-with-bootloader.s37`.

All board differences go in a board layer (`boards/<name>/`): UART pins and baud, LEDs, the optional RF switch GPIO and its polarity, CTUNE source, flash layout (bootloader / app / storage slot / NVM3). The application code must not use `#ifdef` on board names.

## Toolchain
- Gecko SDK **4.4.x LTS** (pinned 4.4.6, the last SDK line with Series 1). Simplicity SDK does not support these parts.
- Builds run in Docker only: `./build.sh APP BOARD` or `./build.sh --all`. `docker/Dockerfile` pins GSDK 4.4.6, slc-cli 6.0.22 (with Java and Python packs), GCC 12.2.rel1 and Simplicity Commander 1.25.0, for linux/amd64 and linux/arm64 (each download has a hash per architecture; change both). It is shared with cube2v0-haos `tools/radio/firmware`. Don't install the toolchain on the host. See README.md for how a build works.
- PHYs are calculated at build time by the SDK's radio configurator for the board's `HFXO_FREQ` (39 MHz). Never ship a `rail_config.c` made for 38.4 MHz; the build checks this.
- SWD: Simplicity Commander from the Docker image, through `scripts/commander.sh` (commands in `docs/flashing.md`). On WSL, attach the J-Link with `usbipd`. Never `--masserase`. Over-the-wire flashing is possible with Gecko bootloader GBLs and `npx @zwave-js/flash`.

## Protocol v2 (UART, ASCII lines, `\n`, 115200 8N1 default)
Dongle → host: `RX:<ts_us>:<rssi_dbm>:<C|T|S|R>:<A|B>:<hex incl CRCs>`, `OK[:…]`, `ERR:<reason>`, `TX:OK:<ts>`/`TX:ERR:<reason>`, and `#…` for log lines.
Host → dongle: `ID?` → `ID:wmbus-efr32:2:<fw>:<board>:<chip>:<eui64>`, `MODES?`, `MODES=C1,T1[,S1]`, `TX:<mode>:<frame>:<hex incl CRCs>`, `ARM:<id>:<mode>:<frame>:<hex incl CRCs>` (one-shot timed response, see `docs/protocol.md`), `ARM?`, `ARM=0`, `DUTY?`, `BOOTLOADER` (also the Z-Wave Serial API enter-bootloader frame `01 03 00 27 DB`, ACKed with `06`; and a lone NAK `15` after 1 s of silence, followed by 200 ms of silence, which is how `npx @zwave-js/flash` starts; `common/zwave_btl.h`), `HANG` (test of the watchdog and escape hatch, `common/rescue.h`), `COMPAT=CUL` (opt-in culfw emulation).
The firmware must silently ignore binary garbage, because wmbusmeters' auto-detect probes for other dongles will be sent to it.

## Hard rules
- Never write into the Z-Wave NVM3 region or the bootloader area from the application. The stick must remain restorable to Z-Wave.
- Always implement and keep `BOOTLOADER` (reboot into the Gecko bootloader). Without it, the only way back is SWD.
- Every image calls `rescue_early()` (`common/rescue.c`: escape hatch on `BOARD_RESCUE_PINS`, then the watchdog) as the first thing in `main()`, before `sl_system_init()`, and `rescue_poll()` in its main loop. Feed the watchdog only there, never from an interrupt.
- Enforce EU duty-cycle limits in firmware for any TX: 868.0–868.6 MHz 1 %, 868.7–869.2 MHz 0.1 %, 869.4–869.65 MHz 10 %.
- Never fall back silently to the default CTUNE. If the calibration value is missing, log it and say so in `ID?`.

## Documentation
Release docs (README.md, DEVELOPMENT.md, boards/README.md, docs/) describe what the firmware does and how to use and extend it. Keep them concise and current; no dated test logs or phase narratives. Put those in `local/history/`.

## Open work
- Verify long-preamble S1 reception while hopping; tune `HOP=` defaults.
- Persist CUL mode (needs storage outside the Z-Wave NVM3); C slow response (1 s); R2.
- Bring up `cube2v0` on hardware; measure the crystal error on the Series 2 kits.
