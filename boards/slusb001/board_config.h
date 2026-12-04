/* Board layer, C side: SLUSB001 / UZB-7 (EFR32ZG14P231F256GM32). Include via board.h.
 * Pins from the Silicon Labs schematic SCH14495-1 "UZB-7 Prototype 1", rev P1
 * (2018-04-29): EFR32ZG14 QFN32, 39 MHz crystal X1, CP2102N bridge. */
#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#define BOARD_NAME          "slusb001"
#define BOARD_CHIP          "zg14"

/* Bare SoC: factory CTUNE is the MFG_CTUNE token in the userdata page. */
#define BOARD_CTUNE_SOURCE  BOARD_CTUNE_SRC_MFG_TOKEN

/* Software-selectable worldwide SAW filters: two SP3T switches (S1 between
 * the radio and the SAWs, S2 between the SAWs and the antenna), both driven
 * by SAW_SEL1 = PB14 and SAW_SEL2 = PB15. The schematic's table:
 *   region  SAW_SEL1  SAW_SEL2  filter
 *   HK      L         L         SF1256-923-02
 *   US      L         H         SF4000-914-06-SX
 *   EU      H         L         SF4000-868-07-SX   <- 868 MHz, used here
 * Undriven (as the 2022 sniffer image left them) the path is undefined. */
#define BOARD_RF_PATH_NAME  "EU-SAW"
#define BOARD_RF_PATH_PINS  { { gpioPortB, 14, 1 }, { gpioPortB, 15, 0 } }

/* Escape hatch (rescue.c): RTS asserted (PB11 low) with DTR not asserted
 * (PC11 high). DTR is on PC11, not PC10 as the schematic's pin list reads:
 * measured on the stick (2026-12-06), PC11 follows DTR and PC10 doesn't.
 * The host can't reset the SoC, so this is checked at the top of main(),
 * which a hang reaches through the watchdog, and in the main loop. Linux asserts both RTS and DTR when a port is opened, and a closed
 * port leaves both inactive (high), so neither an ordinary open nor an
 * unplugged host triggers it; scripts/uart_flash.py sets it on purpose. */
#define BOARD_RESCUE_NAME   "RTS on, DTR off"
#define BOARD_RESCUE_PINS   { { gpioPortB, 11, 0 }, { gpioPortC, 11, 1 } }

/* Other bridge lines on the SoC, not used by the firmware beyond the hatch
 * (leave them inputs: PTI's default pins PB12/PB13 are CTS and SUSPENDN
 * here, and SUSPENDN is a CP2102N output):
 *   PA0 ZW_TXD -> CP2102N RXD     PA1 ZW_RXD <- CP2102N TXD   (USART0 loc 0)
 *   PB11 <- CP2102N RTS            PB12 -> CP2102N CTS
 *   PB13 <- CP2102N SUSPENDN       PC11 <- DTR (measured), PC10 DSR?, PD14 DCD, PD15 RI
 * The SoC's RESETN only goes to test point TP3: the host can't reset it. */

/* No LEDs on the schematic. */
#define BOARD_LED_COUNT     0

#endif /* BOARD_CONFIG_H */
