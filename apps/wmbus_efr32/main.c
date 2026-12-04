/*
 * wmbus-efr32: C1 + T1 + S1 wireless M-Bus receiver (and other-to-meter
 * transmitter) for wmbusmeters, protocol v2.
 * See docs/protocol.md for the protocol and docs/design.md for how it works.
 */
#include <stdio.h>

#include "board.h"
#include "board_rf.h"
#include "build_id.h"
#include "cmd.h"
#include "rescue.h"
#include "ctune.h"
#include "sl_component_catalog.h"
#include "sl_rail_util_init.h"
#include "sl_system_init.h"
#include "sl_system_process_action.h"
#if defined(SL_CATALOG_POWER_MANAGER_PRESENT)
#include "sl_power_manager.h"
#endif
#include "wmbus_rx.h"
#include "wmbus_tx.h"

int main(void)
{
  /* Before anything that could hang (rescue.h). */
  rescue_early();
  sl_system_init();
  rescue_init();
  cmd_init();

  /* Log lines only (#...); the host ignores them. */
  printf("\n#wmbus-efr32 build=%s board=%s chip=%s part=%s\n",
         BUILD_ID, BOARD_NAME, BOARD_CHIP, BUILD_PART);
  rescue_print();
  cmd_report_bootloader();
  ctune_info_t ct;
  ctune_read(&ct);
  ctune_print(&ct);
  board_rf_path_print();

  wmbus_tx_init();
  wmbus_rx_start(sl_rail_util_get_handle(SL_RAIL_UTIL_HANDLE_INST0));

  while (1) {
    rescue_poll();
    sl_system_process_action();
    wmbus_rx_process();
    wmbus_tx_process();
    cmd_poll();
#if defined(SL_CATALOG_POWER_MANAGER_PRESENT)
    sl_power_manager_sleep();
#endif
  }
}
