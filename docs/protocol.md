# Serial protocol (v2)

ASCII lines terminated by `\n` (`\r\n` is accepted), 115200 8N1 by default.

- Lines from the dongle that start with `#` are log text. A host ignores them,
  or shows them in a verbose mode.
- Input lines that contain binary bytes, or are longer than 599 characters,
  are dropped without a reply. Other drivers' auto-detect probes are therefore harmless.
- An unknown command gets `ERR:UNKNOWN`.

## Received frames

```
RX:<ts_us>:<rssi_dbm>:<C|T|S>:<A|B>:<hex>
```

| Field | Meaning |
|---|---|
| `ts_us` | RAIL time (µs, 32-bit, wraps after about 71 minutes) at the end of the sync word |
| `rssi_dbm` | RSSI in dBm |
| `C\|T\|S` | Link mode the frame was received in |
| `A\|B` | Frame format. T and S frames are always reported as A |
| `hex` | The frame from the L field on, **with** its block CRCs. Every CRC has already been checked; frames with a bad CRC are counted in `STATS?` and not sent. The host should check the length against L and the CRCs again, to catch serial line errors (each CRC covers one block, so a lost block shows only in the length) |

Example: `RX:1234567890:-58:T:A:4644972656000018…`

Frames with L = 9 (C, M and A fields only, no CI field) are valid and are
reported. Some meters send them as access-number-only frames.

## Commands

| Host → dongle | Reply |
|---|---|
| `ID?` | `ID:wmbus-efr32:2:<fw>:<board>:<chip>:<eui64>[:CTUNE_MISSING]` |
| `MODES?` | `MODES:<current>:<supported>`, e.g. `MODES:C1,T1:C1,T1,S1` |
| `MODES=<list>` | `OK`. List of `C1`, `T1`, `S1` (`S1M` is accepted as `S1`). `ERR:UNSUPPORTED` for `T2`, `R2`; `ERR:BADARG` otherwise |
| `STATS?` | `STATS:ok=…,crc=…,code=…,header=…,filtered=…,rail=…,overflow=…,hops=…,held=…,switch_us=…,ms_ct=…,ms_s=…` |
| `STATS=0` | `OK`, counters reset |
| `DEBUG=0` / `DEBUG=1` | `OK`. With 1, rejected frames are logged as `#rxerr:<why>:<C\|T\|S>:<rssi>:<L>`, and timing details for hopping and TX are logged too |
| `HOP?` / `HOP=<ct_ms>,<s_ms>` | Dwell times when hopping between the C/T and S PHYs (default `12,3`, each 1–1000) |
| `TX:…`, `ARM:…`, `ARM?`, `ARM=0`, `DUTY?` | See [Transmitting](#transmitting) |
| `BOOTLOADER` | `OK`, then a reboot into the Gecko bootloader. `ERR:NO_UART_BOOTLOADER` if the bootloader can't take an image over the UART (rebooting would just start the application again) |
| `HANG` | Stops feeding the watchdog: the chip resets about 4 s later. For testing the recovery path |
| `COMPAT=CUL` / `COMPAT=V2` | `OK`, then switch protocol. See [CUL compatibility](#cul-compatibility) |

### `ID?`

`fw` is the `git describe` of the build. `board` is the board layer's name
(`slusb001`, `cube2v0`, …), `chip` the chip family (`zg14`, `zgm130s`).
`eui64` is the chip's unique ID and makes a good device identifier.

`CTUNE_MISSING` means the factory crystal calibration wasn't found where the
board says it lives, and the radio runs on the default trim. Expect it to be
off frequency by tens of kHz.

### Link modes

| Mode | Frequency | Notes |
|---|---|---|
| `C1`, `T1` | 868.95 MHz | One PHY receives both at once. Choosing only one filters in software |
| `S1` | 868.3 MHz | Also receives S1-m (short preamble) |
| `C1,T1,S1` | both | Hops between the two PHYs. Loses about a quarter of C/T frames and most short-preamble S1-m frames; see [design.md](design.md#hopping) |

`MODES=C2` is a test mode that receives on the C2 transmit PHY (869.525 MHz),
to check another dongle's transmissions. It isn't listed in `MODES?`, and
frames received in it never trigger `ARM:`.

### `STATS?` counters

| Counter | Meaning |
|---|---|
| `ok` | Frames sent to the host |
| `crc` | Frames with a CRC error |
| `code` | T-mode frames with an invalid 3-of-6 symbol |
| `header` | Frames with an impossible length or header |
| `filtered` | Good frames in a mode not selected by `MODES=` |
| `rail`, `overflow` | Radio errors and receive buffer overflows |
| `hops`, `held` | PHY switches, and switches postponed because a frame was coming in |
| `switch_us` | Longest PHY switch |
| `ms_ct`, `ms_s` | Time spent receiving on each PHY |

## Transmitting

| Host → dongle | Reply |
|---|---|
| `TX:<link>:<A\|B>:<hex>` | `TX:OK:<ts_us>` once sent, or `TX:ERR:<CRC\|DUTY\|BADARG\|BUSY\|RADIO\|LATE\|TIMEOUT>` |
| `ARM:<id>:<C\|T\|S>:<A\|B>:<hex>` | `OK` (or `ERR:CRC`, `ERR:BADARG`, `ERR:DUTY`) at once, then `TX:OK:<ts_us>` or `TX:ERR:…` when the response goes out |
| `ARM?` | `ARM:<id>:<mode>` or `ARM:NONE` |
| `ARM=0` | `OK`, disarmed |
| `DUTY?` | `DUTY:<used_ms>/<limit_ms>,<used_ms>/<limit_ms>,<used_ms>/<limit_ms>` for the three bands below |

`hex` is the frame from the L field on, **with** its block CRCs, exactly as in
an `RX:` line and as sent on air. In frame A, L doesn't count the CRCs; in
frame B it does. The dongle checks the length against L and every CRC before
accepting the frame, and answers `CRC` if they don't match, so a frame damaged
on the serial line is never sent. The CRCs don't cover the fields before `hex`.

Frame B is allowed only on C links: on T and S nothing on air tells B from A,
so a receiver would read frame A.

`ts_us` in `TX:OK` is the RAIL time at the start of the preamble, on the same
clock as the `RX:` timestamps.

| `link` | Direction | Frequency | Modulation |
|---|---|---|---|
| `C` / `C2` | other-to-meter | 869.525 MHz | 50 kbps NRZ 2FSK |
| `T` / `T2` | other-to-meter | 868.3 MHz | 32.768 kcps Manchester |
| `S` / `S2` | both | 868.3 MHz | 32.768 kcps Manchester |
| `C1` | meter-to-other, for testing receivers | 868.95 MHz | 100 kbps NRZ |
| `T1` | meter-to-other, for testing receivers | 868.95 MHz | 100 kcps 3-of-6, frame A only |

### Timed responses (`ARM:`)

`ARM:` waits for the next CRC-valid frame on `<mode>` from meter `<id>` (8 hex
digits, as wmbusmeters prints the ID) and sends the response in the middle of
the EN 13757-4 response window after the end of that frame:

| Mode | Window | Target |
|---|---|---|
| C | 99.5–100.5 ms (fast response) | 100 ms |
| T | 2–3 ms | 2.5 ms |
| S | 3–50 ms | 3.5 ms |

It is one-shot: it disarms when it fires, and a new `ARM:` replaces the old
one. If the window can no longer be met, nothing is sent and the reply is
`TX:ERR:LATE`.

### Duty cycle

Every transmission is checked against the EU limits over a sliding hour,
transmission included. Anything that doesn't fit is refused with
`TX:ERR:DUTY` (or `ERR:DUTY` for `ARM:`).

| Band | Limit | Used by |
|---|---|---|
| 868.0–868.6 MHz | 1 % (36 s/h) | T2, S2 |
| 868.7–869.2 MHz | 0.1 % (3.6 s/h) | C1, T1 test frames |
| 869.4–869.65 MHz | 10 % (360 s/h) | C2 |

## Entering the bootloader

Besides `BOOTLOADER`, the firmware reboots into the Gecko bootloader on:

- the Z-Wave Serial API enter-bootloader frame `01 03 00 27 DB`, which it ACKs
  with `06` as Z-Wave firmware does;
- a lone NAK (`15`) that follows at least 1 s of silence and is followed by
  200 ms of silence. This is how `npx @zwave-js/flash` starts;
- the RTS/DTR escape hatch, on boards that have one. See
  [flashing.md](flashing.md#recovery).

So tools written for Z-Wave sticks can flash this firmware as well.

## CUL compatibility

`COMPAT=CUL` makes the dongle emulate culfw closely enough for wmbusmeters'
`cul` driver. It replies `OK`, then switches the UART to 38400 baud, the rate
that driver uses. `COMPAT=V2` switches back. The setting is not stored: a
reset returns to protocol v2 at the board's baud rate. wmbusmeters never sends
`COMPAT=CUL` itself, so a start script has to.

| Host → dongle | Reply |
|---|---|
| `V` | `V wmbus-efr32 <fw> CUL868-compat` |
| `brc` | `CMODE`: C1 and T1, like culfw's C mode |
| `brt` | `TMODE`: T1 |
| `brs` | `SMODE`: S1 |
| `X21` / `X01` / `X00` | Reporting with RSSI and LQI / without / off |

Frames are `b<hex>` (frame A) or `bY<hex>` (frame B), CRCs included, followed
by `00<rssi>` with `X21`, then CRLF. The RSSI byte is (dBm + 74) × 2.

wmbusmeters' `cul` driver accepts only one link mode: use `:cul:c1`, which
receives C1 and T1. Link modes aren't reported in CUL mode.

On boards whose UART is bridged at a fixed rate (the WSTK development kit),
the baud doesn't change and the host must stay at the board's rate.
