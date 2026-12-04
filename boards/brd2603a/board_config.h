/* Board layer, C side: Silicon Labs ZGM230S Dev Kit (BRD2603A). Include via board.h. */
#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#define BOARD_NAME          "brd2603a"
#define BOARD_CHIP          "zgm230s"

/* Module: factory CTUNE is in DEVINFO->MODXOCAL. */
#define BOARD_CTUNE_SOURCE  BOARD_CTUNE_SRC_DEVINFO

/* No BOARD_RF_PATH_PINS: fixed 868 MHz path.
 * No BOARD_RESCUE_PINS: holding BTN0 PB3 during a reset stays in the
 * bootloader, which checks the button itself. */

/* The on-board debugger bridges the VCOM at its own configured baud. */
#define BOARD_CUL_BAUD      0 /* keep the board baud */

#define BOARD_LED_COUNT     5 /* not used yet */

#endif /* BOARD_CONFIG_H */
