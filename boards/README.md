# Board layer

Each board folder holds every fact that differs between targets. Application code includes [`common/board.h`](../common/board.h) and never tests board names with `#ifdef`.

| File | Side | Contents |
|---|---|---|
| `board.conf` | Build | `BOARD`, `PART`, `SERIES` (2 for Series 2 parts; default 1), `SDID` (selects per-die radioconfs), `RADIOCONF_FAMILY`, `HFXO_FREQ` (crystal; drives the PHY calculation and `SL_DEVICE_INIT_HFXO_FREQ`), `BOARD_COMPONENTS` (extra slc components), `GBL_ARGS` (link base, **app flash limit that keeps clear of the Z-Wave NVM3**, RAM range), optional `GBL_KEYS`, `BOOTLOADER` (SDK bootloader sample to build and merge with the app, for Series 2), `APP_VERSION` and `APP_PRODUCT_ID` for bootloaders that check them, `RELEASE_FORMAT` (`gbl` for Z-Wave products, `s37` for development kits, `kit` for development kits with `BOOTLOADER`; boards without it are not released), and `board_configure()`, which sets UART pins and baud in the generated config headers with `set_pins` / `set_config` |
| `board_config.h` | C | `BOARD_NAME`, `BOARD_CHIP` (reported by `ID?`), `BOARD_CTUNE_SOURCE`, `BOARD_RF_PATH_PINS` (filter/antenna switch and its 868 MHz levels), `BOARD_RESCUE_PINS` (escape hatch), `BOARD_CUL_BAUD`, `BOARD_LED_COUNT` |

## Boards

| Board | Part | SDID | Crystal | CTUNE source | UART | App flash limit | Status |
|---|---|---|---|---|---|---|---|
| `slusb001` | EFR32ZG14P231F256GM32 (UZB-7) | 95 | 39 MHz | MFG token `0x0FE00100` | USART0 PA0/PA1 loc 0, 115200, via CP2102N | 0x30000 | Tested |
| `brd4202a` | ZGM130S037HGN on WSTK BRD4001A | 89 | 39 MHz (module) | DEVINFO | SDK board components: USART0 PA0/PA1 loc 0, J-Link VCOM 115200 | 0x40000 | Tested |
| `cube2v0` | ZGM130S037HGN | 89 | 39 MHz (module) | DEVINFO | USART0 PA0/PA1 loc 0, 115200 | 0x40000 | Untested |
| `brd2603a` | ZGM230SB27HGN (ZGM230S Dev Kit) | 210 | 39 MHz (module) | DEVINFO | SDK board component: USART0 PA8/PA9, VCOM 115200 | 0x08040000 | Doesn't work: RAIL refuses our PHYs on the ZGM230S ([design](../docs/design.md#platform)) |
| `brd4205b` | ZGM230SB27HGN on BRD4001A or BRD4002A | 210 | 39 MHz (module) | DEVINFO | SDK board components: USART0 PA8/PA9, VCOM 115200 (enable PB0) | 0x08040000 | Doesn't work: RAIL refuses our PHYs on the ZGM230S ([design](../docs/design.md#platform)) |
| `brd2705a` | EFR32ZG28B312F1024IM48 (xG28 Explorer Kit) | 235 | 39 MHz | MFG token `0x0FE00100` | SDK board component: USART0 PA8/PA9, VCOM 115200 | 0x08080000 | Tested (RX, TX) |
| `brd2600a` | EFR32FG23B010F512IM48 (FG23 Dev Kit, A01 or later) | 210 | 39 MHz | MFG token `0x0FE00100` | SDK board component: USART0 PA9/PA10, VCOM 115200 | 0x08040000 | Tested (RX, TX); old kits need a Secure Engine upgrade (`docs/flashing.md`) |

### UZB-7 notes

From the Silicon Labs schematic SCH14495-1 and measurements on the stick:

- The EU SAW filter is selected with SAW_SEL1 (PB14) high and SAW_SEL2 (PB15) low.
- The CP2102N's RTS is on PB11 and DTR on PC11 (the schematic's pin list says PC10, but PC10 never moves). These form the escape hatch: RTS asserted, DTR not.
- PTI must stay off: its default pins PB12/PB13 are the bridge's CTS and SUSPEND̅.
- The PA runs from the 1.8 V DC-DC output.
- SWD is on test points TP1 (SWCLK), TP2 (SWDIO), TP10 (SWO), with RESETN on TP3.

### WSTK notes

The WSTK bridges the VCOM at the rate configured in the adapter (default 115200) and ignores the rate the host asks for, so the target can't switch baud at run time. `brd4202a` sets `BOARD_CUL_BAUD` to 0, which keeps the board baud in CUL mode.

## Flash layout

Series 2 parts have no separate bootloader area: main flash starts at 0x08000000 with 24 kB for the bootloader, and the application is linked at 0x08006000. The build merges a UART bootloader (`BOOTLOADER`) into `NAME-with-bootloader.s37`.

The Z-Wave NVM3 sits at the top of flash: 0x74000–0x80000 (48 kB) on a ZGM130S kit running a Z-Wave end device, and the top 48 kB on the UZB-7. The app flash limits keep well clear of it. Other devices may size their NVM3 differently: read back the flash ([SWD backup](../docs/flashing.md#swd-with-simplicity-commander)) to find the NVM3 base before raising a limit.

## Adding a board

Copy a folder and change every value. A board with an SDK board component (like `brd4202a`) lists it in `BOARD_COMPONENTS` and lets the SDK fill the pins; other boards set them in `board_configure()`. The build stops if any pin block is left unconfigured, if `HFXO_FREQ` is missing, if a generated PHY names a different crystal, or if the image runs past the flash limit.

Then run `ctune_probe` on the board to confirm the CTUNE source, crystal, chip identity and bootloader capabilities before flashing `wmbus_efr32`.
