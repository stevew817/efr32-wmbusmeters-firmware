/* Board layer, C side: Silicon Labs xG28 Explorer Kit (BRD2705A). Include via board.h. */
#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#define BOARD_NAME          "brd2705a"
#define BOARD_CHIP          "efr32zg28"

/* Bare SoC: the CTUNE is a manufacturing token, if the kit has one. */
#define BOARD_CTUNE_SOURCE  BOARD_CTUNE_SRC_MFG_TOKEN

/* No BOARD_RF_PATH_PINS: fixed 868 MHz path.
 * No BOARD_RESCUE_PINS: holding BTN0 PC0 during a reset stays in the
 * bootloader, which checks the button itself. */

/* The on-board debugger bridges the VCOM at its own configured baud. */
#define BOARD_CUL_BAUD      0 /* keep the board baud */

#define BOARD_LED_COUNT     2 /* not used yet */

#endif /* BOARD_CONFIG_H */
