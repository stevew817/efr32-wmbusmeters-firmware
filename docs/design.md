# Design

How `apps/wmbus_efr32` receives and transmits, and the platform constraints
behind it. For the wire protocol see [protocol.md](protocol.md); for builds
see [DEVELOPMENT.md](../DEVELOPMENT.md).

## Platform

- **Parts.** ZGM130S (xG13 die, SDID 89, 512 kB / 64 kB) and EFR32ZG14
  (xG14 die, SDID 95, 256 kB / 32 kB), both Series 1. Gecko SDK 4.4.x is the
  last SDK line that supports them. The same SDK also covers the Series 2
  parts: EFR32FG23 (xG23 die, SDID 210, 512 kB / 64 kB) and
  EFR32ZG28 (xG28 die, SDID 235, 1 MB / 256 kB). The timings and measurements
  in this document are from Series 1. On Series 2, every link and the timed
  responses are tested between a `brd2705a` and a `brd2600a`. The T response
  is set up about 0.55 ms ahead there (`lead_us`), against 2.2 ms on Series 1;
  under 0.3 ms it is dropped as `LATE`.
- **AFC and TX on Series 2.** The SDK's radio configurator leaves the
  receiver's frequency correction coupled to the transmitter on the C1/T1 and
  C2 PHYs. After the receiver locked onto noise, the `brd2705a` reported
  `TX:OK` but nothing arrived on the channel. The build patches its copy of
  the configurator to set that coupling (`AFCADJTX`) to zero.
- **RAIL on Z-Wave parts.** The SDK marks these parts `device_no_rail_api`:
  `rail_lib` needs a `wireless_stack` provider, which slc normally only finds
  in the Z-Wave stack or RAILtest. The SDK extension in
  [`slc/wmbus_efr32`](../slc/wmbus_efr32) provides one
  (`wmbus_efr32_rail_stack`), the way RAILtest does. RAIL itself works fine on
  these parts; the restriction is metadata only.
- **No ZGM230S.** On Series 2 modules, `RAIL_ConfigChannels()` only accepts
  signed channel configs, and the SDK has signatures for the Z-Wave PHYs only.
  On a BRD4205B, `wmbus_efr32` stops there with RAIL assert 49
  (`INVALID_MODULE_ACTION`). Unlike the ZGM130S, this isn't just metadata.
  `brd4205b` and `brd2603a` build, but aren't released; `ctune_probe` runs.
- **39 MHz crystal.** Z-Wave designs use a 39 MHz HFXO. The SDK's Mbus radio
  profile hard-codes 38.4 MHz on Series 1, which would put 868.95 MHz at about
  882 MHz. The build runs a copy of the SDK's radio configurator with that one
  value replaced by the board's `HFXO_FREQ`, and fails if any generated
  `rail_config.c` names another crystal frequency. On Series 2 the Mbus
  profile takes the crystal and the preamble length as inputs, which
  `radioconf_xtal.py --series2` adds.
- **CTUNE.** The crystal trim is in DEVINFO on the ZGM130S module and in the
  `MFG_CTUNE` token (userdata page, `0x0FE00100`) on bare EFR32ZG14 boards.
  The SDK silently falls back to a default when it can't find it.
  [`common/ctune.c`](../common/ctune.c) checks the source the board declares
  and reports a missing value in the boot log and in `ID?`.
- **RF path.** Dual-market sticks select a SAW filter with GPIOs. The board
  layer declares them (`BOARD_RF_PATH_PINS`), and
  [`common/board_rf.c`](../common/board_rf.c) drives them as an SDK
  `driver_init` handler, before RAIL initialises.
- **Flash layout.** The image must end below the Z-Wave NVM3 at the top of
  flash. The build refuses an app that links NVM3 itself, and `gbl.py`
  refuses an image that runs past the board's flash limit.

## Receiving C1 and T1 on one PHY

Series 1 has no hardware support for receiving T and C at the same time, so
framing is done in software, as in the xG23 sniffer this is ported from.

- **PHY** (`radio_settings.radioconf`, channel config 0): Base profile, 2FSK,
  100 kbps NRZ, ±50 kHz, 868.95 MHz, sync word `0x543D`. That word ends both
  the T-mode preamble and sync and the first C-mode sync word, so one PHY
  catches both. The C-mode second sync word arrives as the first payload
  bytes.
- **Length** (`wmbus_rx.c`). On sync the packet length is open-ended. 260 µs
  later a RAIL timer peeks at the first 3 bytes and fixes the length:
  `54 CD L` is C frame A, `54 3D L` is C frame B, anything else is T, with L
  decoded from the first two 3-of-6 symbols. Garbage gets a short length so
  that RX restarts quickly.
- **Main loop.** 3-of-6 decoding for T, length check, CRC check of every
  block, mode filter, output. `wmbus_frame.c` (lengths, 3-of-6, CRCs) has
  no hardware dependencies and is unit-tested on the host.

## S1

A second PHY (channel config 1): the SDK's Mbus profile, mode S, 868.3 MHz,
32.768 kcps Manchester, with `mbus_frame_format = NoFormat` so that no
hardware framing or CRC is applied. S then takes the same software path as
C/T: 700 µs after sync the length is fixed from L, and the frame A CRCs are
checked in software.

## Hopping

RAIL's own channel hopping only works within one channel config, and the C/T
and S PHYs can't share one. With `MODES=C1,T1,S1` the firmware alternates
between them from a sleeptimer: 12 ms on C/T, 3 ms on S by default (`HOP=`).
A switch (idle, drain received packets, `RAIL_ConfigChannels`, RX) takes
about 180 µs.

A hop never cuts off a frame in progress. A preamble detect holds the PHY for
2 ms (C/T) or 25 ms (S); a sync detect holds it until the frame completes, up
to the longest possible frame.

Measured in a residential neighbourhood, 15 minutes per setting:

| Setting | C frames | T frames | S frames |
|---|---|---|---|
| `C1,T1` | 73 | 2 | — |
| `C1,T1,S1` | 53 | 1 | 3 |
| `S1` | — | — | 45 |

C/T keeps about 72 % of its frames when hopping, in line with its share of the
time. The S transmitters in that test sent only about 1 ms of preamble
(S1-m style) and are caught only when the radio is already on S as they start
(about 7 %). A standard S1 meter's preamble (about 17 ms) is longer than the
C/T dwell, so it should nearly always be caught, but this hasn't been
verified against a real S1 meter.

## Transmitting

- **PHYs.** C2 has its own PHY (channel config 2: 869.525 MHz, 50 kbps NRZ,
  ±25 kHz). T2 and S2 use the S PHY. The C1/T1 test links use the receive PHY.
  The C PHY sends only the first sync word; the firmware puts the second one
  in front of the frame, mirroring how receive strips it.
- **CRCs from the host.** `TX:` and `ARM:` take the frame with its block CRCs,
  like `RX:` lines. The firmware checks them and sends them unchanged, so they
  also protect the serial line.
- **Radio sharing.** `wmbus_rx_suspend()` stops hopping and leaves the radio
  idle on the TX PHY. The frame goes into a 512-byte RAIL TX FIFO, sent with
  `RAIL_StartTx` or `RAIL_StartScheduledTx`. On completion (or abort, or a
  500 ms timeout) the main loop reports and `wmbus_rx_resume()` restores the
  `MODES=` set.
- **Calibration warm-up.** The first PHY change after boot takes about 146 ms
  (RAIL's one-time calibration), which would miss a 2 ms T response window.
  `wmbus_rx_start()` loads every PHY once at boot.
- **Timed responses.** When a frame matches the armed meter and its CRCs
  pass, `wmbus_tx_on_frame()` schedules the response at once, before the
  frame is printed (printing takes ~16 ms at 115200 baud). Measured between
  two dongles: C responses start 100.03 ms after the meter's frame, S 3.6 ms,
  T 2.6 ms, all inside their windows.
- **Manchester timestamp fix.** On the S PHY, `RAIL_GetTxTimePreambleStart()`
  counts the 48 preamble and sync chips as bits at the 16.384 kbps data rate,
  and reports about 1.47 ms too early. `wmbus_tx.c` adds `S_PREAMBLE_FIX_US`.

### Duty-cycle limiter

`duty.c` keeps 60 one-minute buckets of airtime per band. A bucket counts in
full while any part of it is inside the last hour, so the limiter errs on the
safe side by up to a minute. A transmission is allowed only if its occupied
bandwidth (Carson's rule plus 2 × 60 ppm crystal error) lies inside one band,
and its worst-case airtime (preamble, sync, data, plus 1 ms for ramp-up)
keeps the band within its hourly limit. The clock is the 64-bit sleeptimer,
since RAIL time wraps too soon for an hour window.

## Rescue path

`rescue_early()` ([`common/rescue.c`](../common/rescue.c)) is the first
call in `main()`, before `sl_system_init()`. It checks the escape-hatch pins
using registers and a busy-wait only, then starts the watchdog, so a hang
anywhere in SDK or RAIL initialisation still ends in a reset. `rescue_poll()`
in the main loop feeds the watchdog and checks the hatch again. A periodic
sleeptimer keeps the loop running when the receiver is idle. Every path into
the bootloader stops the watchdog first, so it can't cut an upload short.

On Series 2 the SDK's `sl_device_init_clocks()` would switch the running
watchdog from the 1 kHz ULFRCO to a 32 kHz clock, cutting the 4 s timeout to
125 ms. The build removes that line from the generated code.

[`common/zwave_btl.c`](../common/zwave_btl.c) recognises the Z-Wave
enter-bootloader frame and the zwave-js lone NAK in the raw byte stream.
wmbusmeters' auto-detect probes are multi-byte frames starting with other
bytes, so they never match.

## Known limitations

- CUL mode isn't stored: it needs flash storage outside the Z-Wave NVM3,
  which isn't designed yet.
- The C slow response (1 s) isn't offered.
- The T response has about 2 ms of slack in the main loop. Moving the match
  into the RX interrupt would make it independent of main-loop latency.
- The wmbusmeters driver doesn't use `ARM:`. It sends with `TX:`, at once, so
  it can't hit a meter's response window.
- Not implemented: R2.
