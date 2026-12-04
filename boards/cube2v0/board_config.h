/* Board layer, C side: Cube-2v0-EU (ZGM130S037HGN). Include via board.h. */
#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#define BOARD_NAME          "cube2v0"
#define BOARD_CHIP          "zgm130s"

/* SiP module: factory CTUNE is in DEVINFO->MODXOCAL. */
#define BOARD_CTUNE_SOURCE  BOARD_CTUNE_SRC_DEVINFO

/* Fixed 868 MHz path; no band switch. */
/* No RF path GPIOs: fixed 868 MHz path (no BOARD_RF_PATH_PINS). */

/* No LEDs known to be wired to the module. */
#define BOARD_LED_COUNT     0

#endif /* BOARD_CONFIG_H */
