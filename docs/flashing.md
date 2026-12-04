# Flashing, recovery and returning to Z-Wave

The firmware is delivered as a GBL for the stick's Gecko bootloader, the same
format Z-Wave firmware updates use. It is written over the stick's UART: no
debugger needed, as long as the bootloader accepts the image.

The application never writes to the bootloader or to the Z-Wave NVM3 area,
and each board's image is checked at build time to stay below it. Going back
to Z-Wave leaves the network data as it was. Still, back up the NVM first if
the stick was ever in a Z-Wave network.

## Tools

- **`npx @zwave-js/flash <port> <file.gbl>`** works from Z-Wave firmware and
  from this firmware alike. It leaves the stick in the bootloader; replug it,
  or use `uart_flash.py run`.
- **[`scripts/uart_flash.py`](../scripts/uart_flash.py)** needs only Python 3
  on Linux:
  ```bash
  scripts/uart_flash.py /dev/ttyUSB0 probe              # what answers: firmware, bootloader menu, nothing
  scripts/uart_flash.py /dev/ttyUSB0 flash wmbus_efr32.gbl
  scripts/uart_flash.py /dev/ttyUSB0 bootloader         # stop at the bootloader menu
  scripts/uart_flash.py /dev/ttyUSB0 run                # leave the bootloader menu
  ```
  `--via command|zwave|hatch` picks how it enters the bootloader (`auto`
  tries them in that order). It decodes the bootloader's errors, for example
  `file error 0x45`: the signature doesn't verify.

## UZB-7 (`slusb001`)

Builds for this board produce two GBLs, both signed and encrypted with the
public Z-Wave SDK key sets:

| File | Keys | Notes |
|---|---|---|
| `wmbus_efr32.gbl` | `controller` | Same keys as Silicon Labs' EFR32ZG14 controller images. Try this first |
| `wmbus_efr32-sample-keys.gbl` | `sample` | If the stick refuses the first one |

A refused image costs nothing: the bootloader rejects it at the first block,
before anything is written.

### Version check on the stock bootloader

The UZB-7's stock bootloader (v1.7.1) only accepts an application whose
version is **strictly higher** than the installed one and whose product ID
matches. Otherwise the upload stops at block 1 with `file error 0x18`. The
`slusb001` board sets `APP_VERSION` (7.11.2, one above the stock 7.11.1
Serial API) and the Z-Wave controller product ID in
[`boards/slusb001/board.conf`](../boards/slusb001/board.conf). As a
consequence:

- Flashing a new build onto a stick that already runs this firmware needs a
  higher `APP_VERSION`. Raise it by one at a time: each step raises the floor
  for going back.
- Going back to Z-Wave needs a Z-Wave image with a higher version, for example
  the GSDK's `zwave_ncp_serial_api_controller_BRD4201A.gbl` (7.21.6, controller
  keys). The stock 7.11.1 can't be reinstalled.

Aeotec publishes a replacement bootloader for this stick,
`SLUSB7000A-bootloader-nolimit.gbl` (Gecko bootloader v2.3.1, signed with the
controller key), which has no version check. Flash it like any GBL with
`uart_flash.py flash … --no-run`, then choose "2. run" in the menu: the
bootloader installs itself and the application is erased, so flash this
firmware again afterwards. From then on any version can be flashed, in either
direction.

## Development kit (`brd4202a`)

The WSTK's bootloader is often OTA-only and can't take an image over the UART
(`BOOTLOADER` answers `ERR:NO_UART_BOOTLOADER`). Flash the `.s37` over the
kit's on-board J-Link instead:

```bash
scripts/commander.sh flash out/brd4202a/wmbus_efr32/wmbus_efr32.s37
```

## Series 2 development kits

`brd2705a` and `brd2600a`.

Series 2 chips keep the bootloader in main flash, below the application, and
the bootloader on a kit (if any) is usually OTA-only. The first time, flash
the application together with the UART XMODEM bootloader over the on-board
J-Link, with Simplicity Commander:

```bash
scripts/commander.sh flash out/brd2705a/wmbus_efr32/wmbus_efr32-with-bootloader.s37
```

This replaces the kit's bootloader, and leaves the Z-Wave NVM3 at the top of
flash alone. After that, update over USB with the GBL:

```bash
scripts/uart_flash.py /dev/ttyACM0 flash wmbus_efr32.gbl
```

The bootloader takes unsigned GBLs. If the firmware doesn't answer, hold BTN0
while pressing reset to stay in the bootloader, then flash.

The EFR32ZG28 and EFR32FG23 kits have their crystal trim in a manufacturing
token, if it was programmed. `ID?` ends in `CTUNE_MISSING` if not, and the
radio runs on the SDK's default for the board. `scripts/commander.sh ctune get`
shows the token and the factory value in the kit's EEPROM. If `Board` has a
value (neither kit tested had one), this copies it to the token:

```bash
scripts/commander.sh ctune autoset
```

To go back to Z-Wave, flash a Z-Wave demo and its matching bootloader for the
board from Simplicity Studio: the UART bootloader doesn't do OTA updates.

### Secure Engine firmware on the BRD2600A

With Secure Engine firmware 2.0.2, the BRD2600A goes silent after a soft
reset (`BOOTLOADER`, a GBL update, the watchdog) until
`scripts/commander.sh device reset`. Upgrading to 2.2.6 fixed it. Check the
version with:

```bash
scripts/commander.sh security status
```

The upgrade can't be undone. The SDK has it as an application,
`util/se_release/public/s2c3_se_fw_upgrade_app_2v2p6.hex` (xG23 only). Copy it
out of the Docker image, flash it, reset the board, and leave it powered for a
minute:

```bash
docker run --rm wmbus-efr32-builder:gsdk-4.4.6 cat /opt/gecko_sdk_4.4.6/util/se_release/public/s2c3_se_fw_upgrade_app_2v2p6.hex > out/se_upgrade.hex
```

```bash
scripts/commander.sh flash out/se_upgrade.hex
```

```bash
scripts/commander.sh device reset
```

It overwrites the bootloader and application, so flash the
`-with-bootloader.s37` again afterwards.

## Recovery

Every image has three ways back to the bootloader that don't depend on a
working command loop:

- **Watchdog.** About 4 s, fed only from the main loop. A hang or crash
  becomes a reset. `HANG` triggers it on purpose; the next boot logs
  `#reset cause=… (wdog)`.
- **Escape hatch.** On boards with `BOARD_RESCUE_PINS`, holding a pattern on
  the USB-UART bridge's handshake lines for 50 ms reboots into the bootloader.
  It is checked first thing at boot (before any SDK initialisation) and again
  in the main loop. On the UZB-7 the pattern is RTS asserted with DTR not
  asserted. Opening a port normally asserts both, so it isn't triggered by
  accident. `uart_flash.py … --via hatch` holds the pattern until the
  bootloader menu appears; a hung image reaches it through the watchdog
  reset.
- **Z-Wave entry paths.** The Serial API enter-bootloader frame and the lone
  NAK that zwave-js sends (see [protocol.md](protocol.md#entering-the-bootloader)).

The boot log shows what applies:

```
#reset cause=0x00000800 (wdog)
#rescue hatch="RTS on, DTR off" PB11=0 PC11=1 wdog_ms=4000 now PB11=1 PC11=1
#bootloader version=2.3.1 caps=0x001000f0 uart=yes
#ctune source=mfg_token value=… applied=…
#rfpath EU-SAW PB14=1 PB15=0
```

If none of that works, the last resort is SWD (next section). On the UZB-7 the
SWD pins are on test points TP1 (SWCLK), TP2 (SWDIO) and TP3 (RESETN).

## SWD with Simplicity Commander

[`scripts/commander.sh`](../scripts/commander.sh) runs the Simplicity
Commander in the build image, so only Docker on Linux (or WSL, with the J-Link
attached by `usbipd`) is needed. Files must be below the current directory. An
installed `commander` takes the same arguments. It works with a kit's on-board J-Link, or any J-Link wired to the stick (then add
`--device`, for example `--device EFR32ZG14P231F256GM32`).

```bash
scripts/commander.sh device info
```

```bash
scripts/commander.sh ctune get
```

These commands reset the target. Back up before flashing a device whose firmware you want to keep. On Series 1,
also read `@bootloader`; on Series 2 the bootloader is part of `@mainflash`.

```bash
scripts/commander.sh readmem --region @mainflash --outfile mainflash.hex
```

```bash
scripts/commander.sh readmem --region @userdata --outfile userdata.hex
```

Flashing erases only the pages the file covers, and verifies them. Never use
`--masserase`: it wipes the Z-Wave NVM3. Restoring a backup is a flash too:

```bash
scripts/commander.sh flash mainflash.hex
```

## Returning to Z-Wave

1. Enter the bootloader: `scripts/uart_flash.py <port> bootloader`.
2. Send a Z-Wave Serial API GBL that the bootloader accepts (signed with the
   right keys, and with a higher version on a stock UZB-7 bootloader):
   `scripts/uart_flash.py <port> flash <zwave.gbl>`, or `npx @zwave-js/flash`.
3. The Z-Wave NVM is where it was, so the controller comes back with its
   network.
