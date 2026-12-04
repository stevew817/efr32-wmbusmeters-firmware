# Development

## Building

Builds run in Docker, on an x86-64 or 64-bit Arm (aarch64) host; nothing else
is needed. Images built on the two are equivalent but not byte-identical: the
C library's functions end up at different addresses.

```bash
./build.sh wmbus_efr32 slusb001
```

```bash
./build.sh --all
```

`./build.sh --list` lists apps and boards. The image
([`docker/Dockerfile`](docker/Dockerfile)) pins, by SHA-256, Gecko SDK 4.4.6
(the last line with Series 1 support), slc-cli 6.0.22 with its Java and
Python packs, GCC 12.2.rel1, and Simplicity Commander 1.25.0. The first build downloads about 1.5 GB. If
Docker listens on a non-default socket, set `DOCKER_HOST`.

Output lands in `out/BOARD/APP/` (gitignored):

| File | What it is |
|---|---|
| `NAME.gbl` | Image for the Gecko bootloader. Unsigned, unless the board's `board.conf` sets `GBL_KEYS`: then it is signed and encrypted with the first Z-Wave SDK key set listed |
| `NAME-<set>-keys.gbl` | With `GBL_KEYS` only: the same image for each further key set |
| `NAME.hex` | The image for an SWD probe. Writes only the image's own pages |
| `NAME.s37` | The same image as S-records, for Simplicity Commander or Studio |
| `NAME-with-bootloader.s37`, `bootloader.s37` | With `BOOTLOADER` only (Series 2 kits): the image merged with a UART XMODEM bootloader, and that bootloader alone |
| `NAME.out`, `NAME.map`, `NAME.bin` | ELF, linker map, flat image |
| `rail_config.[ch]`, `radioconf_generation_log.json` | The generated PHYs, for review |

### How a build works

1. `board.conf` and `app.conf` are sourced. The app folder, `common/` and the
   SDK files listed in `SDK_SOURCES` are copied into a work folder.
2. Every PHY is calculated for the board's `HFXO_FREQ`. Base-profile
   radioconfs get an `xtal_frequency_hz` override; for the Mbus profile, which
   forces 38.4 MHz on Series 1, the build runs a patched copy of the SDK's
   radio configurator.
3. `slc generate` for `PART`, with the radio configurator and Python pack as
   tool packs, so `rail_config.c` is generated headlessly.
4. `board_configure()` fills in pins and baud in the generated config
   headers; on Series 2 the SDK's watchdog clock selection is removed (see
   [docs/design.md](docs/design.md#rescue-path)); `board_config.h` and `build_id.h` (git describe, board, part) are
   added.
5. `make`, then checks. The build fails if:
   - a generated `rail_config.c` names a different crystal, or a radioconf
     produced none;
   - a pin block is left unconfigured;
   - the app links NVM3 (the linker would place it on top of Z-Wave's);
   - the image runs past the board's flash limit (`gbl.py --flash-end`);
   - the bootloader (if the board builds one) doesn't end below the app.

   With `GBL_KEYS`, `gbl.py` signs and encrypts the GBL with the Z-Wave SDK
   key sets in the GSDK, then decrypts it and verifies the signature before
   writing it. `scripts/gbl.py info --encrypt-key … --verify-key …` checks any
   GBL the same way.

## CI and releases

[`.github/workflows/build.yml`](.github/workflows/build.yml) runs the host
tests and `./build.sh --all` on pull requests and pushes to `main`, and
uploads the images as a workflow artifact. The builder image's layers are
cached between runs; `SKIP_IMAGE_BUILD=1` makes `build.sh` use the image CI
loaded instead of building its own.

[`.github/workflows/release.yml`](.github/workflows/release.yml) builds
`wmbus_efr32` for every board with `RELEASE_FORMAT` in its `board.conf` and
attaches the files to a **draft** release, to be checked and published by hand:

- push a tag `v*`, or
- run the workflow by hand with a tag name and a commit or branch; the tag is
  created when the draft is published.

The firmware's build ID (`git describe --tags`) must equal the tag, or the
release fails. Files are named `wmbus_efr32-TAG-BOARD.gbl` (plus
`-sample-keys.gbl` for `slusb001`), `wmbus_efr32-TAG-BOARD.s37` and, for
Series 2 kits, `wmbus_efr32-TAG-BOARD-with-bootloader.s37`, with `SHA256SUMS`. `scripts/package-release.sh TAG DIST` does the same locally
after the builds.

## Tests

Host unit tests (ASan/UBSan) for the SDK-independent code: frame lengths,
3-of-6, CRCs and frame building, the duty-cycle limiter, the Z-Wave bootloader
entry detection, and `uart_flash.py` against a fake stick on a pty.

```bash
make -C tests
```

## Layout

| Path | Contents |
|---|---|
| `apps/wmbus_efr32/` | The firmware: receiver, transmitter, duty-cycle limiter, CUL compatibility, protocol commands |
| `apps/ctune_probe/` | Bring-up tool: prints the CTUNE sources and applied value, chip identity, EUI-64 and bootloader capabilities every 5 s |
| `apps/wmbus_collector/` | The SDK's stock `rail_soc_wmbus_collector` (T1 only) with our `main.c`, for comparing against a known-good receiver |
| `boards/<board>/` | Board layer; see [boards/README.md](boards/README.md) |
| `common/` | Shared by every app: board API, CTUNE, command loop (`ID?`, `BOOTLOADER`, `HANG`), rescue path, Z-Wave bootloader entry, RF path |
| `slc/wmbus_efr32/` | SDK extension, mounted into the SDK at build time |
| `scripts/` | Build helpers (`build-in-container.sh`, `set_pins.py`, `set_config.py`, `radioconf_xtal.py`, `gbl.py`), `uart_flash.py`, `commander.sh` |
| `docker/` | Firmware build image |
| `tests/` | Host unit tests |

An app is a folder with `<app>.slcp`, `app.conf` (name, stock SDK sources to
copy in) and its sources. Every app must call `rescue_early()` first thing in
`main()` and `rescue_poll()` in its main loop, and keep `BOOTLOADER` working.

## Rules for contributions

- Board differences go in the board layer. Application code doesn't test
  board names with `#ifdef`.
- Never write to the Z-Wave NVM3 area or the bootloader from the application.
- Feed the watchdog only from `rescue_poll()` in the main loop, never from an
  interrupt.
- Any transmission must go through the duty-cycle limiter.
- Never fall back silently to the default CTUNE.
- Unknown or binary input gets no reply (except `ERR:UNKNOWN` for an unknown
  text command): other drivers' auto-detect probes will be sent to the stick.

## Hardware access

- **SWD:** [`scripts/commander.sh`](scripts/commander.sh) (Simplicity
  Commander from the build image); see
  [docs/flashing.md](docs/flashing.md#swd-with-simplicity-commander). Take a
  backup before flashing a device whose firmware you want to keep.
- **UART:** [`scripts/uart_flash.py`](scripts/uart_flash.py); see
  [docs/flashing.md](docs/flashing.md).
- On WSL, attach USB devices with `usbipd`.

## The wmbusmeters driver

The host driver is `src/wmbus_efr32.cc` on the `efr32` branch of
[stevew817/wmbusmeters](https://github.com/stevew817/wmbusmeters/tree/efr32),
on its way upstream. Check that branch out, build it as wmbusmeters' README
describes, and run it against a stick:

```bash
build/wmbusmeters --verbose /dev/ttyUSB0:efr32:c1,t1
```

The driver detects the stick with `ID?` (also in `auto`, probed after the
other dongles), uses the EUI-64 as the device ID, sets link modes with
`MODES=`, and checks the length and CRCs of `RX:` lines and strips the CRCs. It
sends wmbusmeters' `send:` telegrams (`wmbus_c_field` only) with `TX:`, adding
L and the CRCs. Its tests are
`tests/test_efr32.sh` (a shell dongle through `CMD()`) and
`testinternals efr32_detect`.

## Origins

The C1/T1 receiver is a port of
[stevew817/wmbus_sniffer_mode_ct_efr32xg23](https://github.com/stevew817/wmbus_sniffer_mode_ct_efr32xg23)
(an xG23 sniffer) to Series 1, with CRC checking added. The wmbusmeters
`efr32` driver started from the `dongle/efr32` branch of
[stevew817/wmbusmeters](https://github.com/stevew817/wmbusmeters) and was
rewritten on current upstream for this protocol.
