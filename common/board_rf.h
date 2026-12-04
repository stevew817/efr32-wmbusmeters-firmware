/*
 * RF path GPIOs of the board (antenna or SAW filter switches), from
 * BOARD_RF_PATH_PINS in boards/<board>/board_config.h.
 *
 * board_rf_path_init() runs as a driver_init event handler (component
 * wmbus_efr32_board_rf), so sl_system_init() calls it before the radio stack
 * (RAIL) is initialised: the 868 MHz path is selected before the radio is
 * ever used (CLAUDE.md). Boards without BOARD_RF_PATH_PINS have a fixed path.
 */
#ifndef BOARD_RF_H
#define BOARD_RF_H

void board_rf_path_init(void);

/* Logs "#rfpath <name> P<port><pin>=<level> ..." or "#rfpath fixed". */
void board_rf_path_print(void);

#endif /* BOARD_RF_H */
