/*
 * Line commands from the host (see CLAUDE.md, protocol v2).
 *
 * Every image handles ID? and BOOTLOADER here. Apps add their own commands
 * by defining cmd_app_handle(). BOOTLOADER must always stay: without it
 * the only way back to the Z-Wave firmware is SWD. It answers OK and reboots
 * into the Gecko bootloader, or ERR:NO_UART_BOOTLOADER when the installed
 * bootloader cannot take an image over a serial line (OTA/storage-only).
 * The Z-Wave Serial API's enter-bootloader frame (01 03 00 27 DB, as zwave-js
 * and scripts/uart_flash.py --via zwave send it) is ACKed with 0x06 and
 * does the same as BOOTLOADER (zwave_btl.h). So does a lone NAK (0x15) after
 * 1 s of silence and followed by 200 ms of silence, which is how
 * `npx @zwave-js/flash` starts; nothing is sent back to it.
 * HANG answers OK and stops feeding the watchdog, to test the rescue path
 * (rescue.h): a reset after about 4 s, or the bootloader if the escape
 * hatch is held. Binary garbage (for
 * example other dongles' auto-detect probes) is dropped silently.
 */
#ifndef CMD_H
#define CMD_H

#include <stdbool.h>

/* Call once after the iostreams are up. */
void cmd_init(void);

/* App commands: return true if the line was handled (and answered). The
 * default (weak) handles nothing, so the line gets ERR:UNKNOWN. */
bool cmd_app_handle(const char *line);

/* Prints "#bootloader ..." (version, capabilities, UART upload yes/no). */
void cmd_report_bootloader(void);

/* Call from the main loop; never blocks. */
void cmd_poll(void);

#endif /* CMD_H */
