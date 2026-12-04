/*
 * main() for the stock-SDK reference wM-Bus collector.
 *
 * Based on the Gecko SDK 4.4.6 RAIL sample main
 * (app/flex/example/rail/common/main/main.c, Copyright 2018 Silicon
 * Laboratories Inc., SPDX-License-Identifier: Zlib). Altered: bare metal
 * only; prints a banner and the CTUNE report at boot; polls line commands
 * (BOOTLOADER) from the super loop; escape hatch and watchdog (rescue.h).
 */
#include "sl_component_catalog.h"
#include "sl_system_init.h"
#include "sl_system_process_action.h"
#if defined(SL_CATALOG_POWER_MANAGER_PRESENT)
  #include "sl_power_manager.h"
#endif
#include <stdio.h>

#include "app_init.h"
#include "app_process.h"
#include "board.h"
#include "build_id.h"
#include "cmd.h"
#include "rescue.h"
#include "ctune.h"

int main(void)
{
  rescue_early();
  sl_system_init();
  rescue_init();
  cmd_init();

  printf("\n#wmbus_collector (stock SDK sample) build=%s board=%s part=%s\n",
         BUILD_ID, BOARD_NAME, BUILD_PART);
  rescue_print();
  cmd_report_bootloader();
  ctune_info_t ct;
  ctune_read(&ct);
  ctune_print(&ct);

  RAIL_Handle_t rail_handle = app_init();

  while (1) {
    rescue_poll();
    sl_system_process_action();
    app_process_action(rail_handle);
    cmd_poll();
#if defined(SL_CATALOG_POWER_MANAGER_PRESENT)
    sl_power_manager_sleep();
#endif
  }
}
