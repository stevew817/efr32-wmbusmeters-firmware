/* Board layer, C side: Silicon Labs EFR32FG23 Dev Kit (BRD2600A, revision A01 or later). Include via board.h. */
#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#define BOARD_NAME          "brd2600a"
#define BOARD_CHIP          "efr32fg23"

/* Bare SoC: the CTUNE is a manufacturing token, if the kit has one. */
#define BOARD_CTUNE_SOURCE  BOARD_CTUNE_SRC_MFG_TOKEN

/* No BOARD_RF_PATH_PINS: fixed 868 MHz path.
 * No BOARD_RESCUE_PINS: holding BTN0 PB1 during a reset stays in the
 * bootloader, which checks the button itself. */

/* The on-board debugger bridges the VCOM at its own configured baud. */
#define BOARD_CUL_BAUD      0 /* keep the board baud */

#define BOARD_LED_COUNT     1 /* not used yet */

#endif /* BOARD_CONFIG_H */
