/* Board layer, C side: BRD4202A ZGM130S radio board on a WSTK. Include via board.h. */
#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#define BOARD_NAME          "brd4202a"
#define BOARD_CHIP          "zgm130s"

/* SiP module: factory CTUNE is in DEVINFO->MODXOCAL. */
#define BOARD_CTUNE_SOURCE  BOARD_CTUNE_SRC_DEVINFO

/* Fixed path to the SMA connector; no band switch. */
/* No RF path GPIOs: fixed 868 MHz path (no BOARD_RF_PATH_PINS). */

/* The VCOM goes through the WSTK adapter, which bridges at the baud stored in
 * the adapter (default 115200), whatever baud the host asks for. Change it
 * with Simplicity Commander:
 *   commander vcom config --baudrate <baud> --handshake none [--store]
 * The firmware can't change the adapter's baud, so a runtime switch would break the
 * link. CUL compat therefore stays at the board baud; wmbusmeters opening the port
 * at 38400 still works. If the adapter baud is changed, change
 * SL_IOSTREAM_USART_VCOM_BAUDRATE in board.conf to match. */
#define BOARD_CUL_BAUD      0 /* keep the board baud */

/* LED0 PF4, LED1 PF5 (active high), from the SDK board config. Not used yet. */
#define BOARD_LED_COUNT     2

#endif /* BOARD_CONFIG_H */
