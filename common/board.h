/*
 * Board layer entry point. Applications include this, never board_config.h
 * directly, and never test board names with #ifdef: every difference between
 * boards is a BOARD_* value set in boards/<board>/board_config.h.
 */
#ifndef BOARD_H
#define BOARD_H

/* Values for BOARD_CTUNE_SOURCE: where the factory HFXO CTUNE lives. */
#define BOARD_CTUNE_SRC_DEVINFO    1 /* module calibration, DEVINFO->MODXOCAL */
#define BOARD_CTUNE_SRC_MFG_TOKEN  2 /* MFG_CTUNE token, userdata page 0x0FE00100 */

#include "board_config.h"

#if !defined(BOARD_NAME) || !defined(BOARD_CHIP) || !defined(BOARD_CTUNE_SOURCE)
#error "board_config.h must define BOARD_NAME, BOARD_CHIP and BOARD_CTUNE_SOURCE"
#endif

/* RF path GPIOs (antenna or SAW filter switches), optional: a board that has
 * them defines BOARD_RF_PATH_PINS as { { port, pin, level }, ... } and
 * BOARD_RF_PATH_NAME. They are set before RAIL is initialised (board_rf.c).
 * Without them the board's 868 MHz path is fixed. */
#if defined(BOARD_RF_PATH_PINS) && !defined(BOARD_RF_PATH_NAME)
#error "BOARD_RF_PATH_PINS needs BOARD_RF_PATH_NAME"
#endif

/* Escape hatch into the bootloader, optional: host-driven input pins, as
 * BOARD_RESCUE_PINS { { port, pin, trigger_level }, ... } and
 * BOARD_RESCUE_NAME. All must sit at their trigger level for 50 ms at boot
 * or in the main loop (rescue.c). The pins must be used for nothing else. */
#if defined(BOARD_RESCUE_PINS) && !defined(BOARD_RESCUE_NAME)
#error "BOARD_RESCUE_PINS needs BOARD_RESCUE_NAME"
#endif

/* UART baud in CUL compat mode. wmbusmeters' cul driver opens the port at
 * 38400, which matters when the host sees our UART directly or through a
 * bridge that follows the host's baud (CP210x, FTDI). A board whose bridge
 * has its own configured baud (the WSTK adapter, set with Commander) sets
 * 0: keep the board baud, as the host's 38400 never reaches the wire there. */
#ifndef BOARD_CUL_BAUD
#define BOARD_CUL_BAUD 38400u
#endif

#endif /* BOARD_H */
