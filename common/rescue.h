/*
 * Ways back into the Gecko bootloader that don't depend on the UART protocol
 * working: an escape hatch on two host-driven pins, and a watchdog that turns
 * a hang into a reset so the hatch is checked again.
 *
 * Why: a GBL that the bootloader accepts but that hangs or crash-loops after
 * it starts leaves no way back except SWD. `BOOTLOADER` needs a working
 * command loop, and the bootloader starts by itself only when there is no
 * valid application. On the SLUSB001 the host can't even reset the SoC
 * (RESETN only goes to a test point), so the hatch relies on the watchdog:
 * hang -> watchdog reset -> hatch check at the top of main().
 *
 * The hatch pins are optional, per board: BOARD_RESCUE_PINS in
 * boards/<board>/board_config.h, as { { port, pin, trigger_level }, ... },
 * and BOARD_RESCUE_NAME. Every pin must sit at its trigger level for
 * RESCUE_HOLD_MS. Each pin gets a pull towards the opposite level, so an
 * undriven line never triggers. The watchdog runs on every board.
 */
#ifndef RESCUE_H
#define RESCUE_H

#include <stdint.h>

/* Watchdog period: ULFRCO (about 1 kHz), 4097 cycles, so about 4 s. */
#define RESCUE_WDOG_MS 4000u
/* How long the hatch pattern must be held. */
#define RESCUE_HOLD_MS 50u

/* First thing in main(), before sl_system_init(): records the reset cause,
 * checks the hatch (rebooting into the bootloader if it's set), then starts
 * the watchdog. Uses only registers, emlib and a busy-wait on the reset
 * clock. */
void rescue_early(void);

/* After sl_system_init(): a periodic wake-up so that the main loop, and with
 * it rescue_poll(), runs at least every RESCUE_WDOG_MS / 4 even when nothing
 * else happens. */
void rescue_init(void);

/* From the main loop, every pass: feeds the watchdog and checks the hatch
 * pattern again (held for RESCUE_HOLD_MS), for a firmware whose loop runs
 * but whose UART protocol doesn't (wrong baud, broken parser). Never feed
 * the watchdog from an interrupt: a stuck main loop must end in a reset. */
void rescue_poll(void);

/* Logs "#reset cause=0x... (<names>)" and "#rescue <pins>|none wdog_ms=...". */
void rescue_print(void);

/* Stops the watchdog, so it doesn't follow the chip into the bootloader and
 * cut an XMODEM upload short, then calls bootloader_rebootAndInstall(). */
void rescue_reboot_to_bootloader(void);

/* HANG: stops feeding the watchdog and spins with interrupts on, to prove
 * that a hang ends in a reset (and, with the hatch held, in the
 * bootloader). Does not return. */
void rescue_hang(void);

#endif /* RESCUE_H */
