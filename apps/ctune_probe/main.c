/*
 * CTUNE probe (bring-up tool).
 *
 * Prints, every 5 s so a host that opens the port late still sees it:
 *   #ctune_probe build=... board=... part=...
 *   #chip sdid=.. devinfo_part=0x........ family=.. number=.. flash_kb=.. ram_kb=..
 *   #eui64 xxxxxxxxxxxxxxxx
 *   #hfxo freq=39000000
 *   #bootloader version=x.y.z caps=0x... uart=yes|no
 *   #ctune ...                       (see common/ctune.c)
 * and handles BOOTLOADER (common/cmd.c).
 */
#include <stdio.h>

#include "board.h"
#include "build_id.h"
#include "cmd.h"
#include "ctune.h"
#include "em_device.h"
#include "em_system.h"
#include "sl_device_init_hfxo_config.h"
#include "sl_sleeptimer.h"
#include "sl_system_init.h"
#include "sl_system_process_action.h"
#include "rescue.h"

#define REPORT_PERIOD_MS 5000

#if defined(_SILICON_LABS_32B_SERIES_2)
#define _DEVINFO_PART_DEVICE_FAMILY_MASK   _DEVINFO_PART_FAMILY_MASK
#define _DEVINFO_PART_DEVICE_FAMILY_SHIFT  _DEVINFO_PART_FAMILY_SHIFT
#define _DEVINFO_PART_DEVICE_NUMBER_MASK   _DEVINFO_PART_DEVICENUM_MASK
#define _DEVINFO_PART_DEVICE_NUMBER_SHIFT  _DEVINFO_PART_DEVICENUM_SHIFT
#endif

static void report(void)
{
  uint32_t part = DEVINFO->PART;
  uint32_t msize = DEVINFO->MSIZE;
  uint64_t eui64 = SYSTEM_GetUnique();

  printf("#ctune_probe build=%s board=%s chip=%s part=%s\n",
         BUILD_ID, BOARD_NAME, BOARD_CHIP, BUILD_PART);
  printf("#chip sdid=%d devinfo_part=0x%08lx family=%lu number=%lu flash_kb=%lu ram_kb=%lu\n",
         _SILICON_LABS_GECKO_INTERNAL_SDID, (unsigned long)part,
         (unsigned long)((part & _DEVINFO_PART_DEVICE_FAMILY_MASK) >> _DEVINFO_PART_DEVICE_FAMILY_SHIFT),
         (unsigned long)((part & _DEVINFO_PART_DEVICE_NUMBER_MASK) >> _DEVINFO_PART_DEVICE_NUMBER_SHIFT),
         (unsigned long)((msize & _DEVINFO_MSIZE_FLASH_MASK) >> _DEVINFO_MSIZE_FLASH_SHIFT),
         (unsigned long)((msize & _DEVINFO_MSIZE_SRAM_MASK) >> _DEVINFO_MSIZE_SRAM_SHIFT));
  printf("#eui64 %08lx%08lx\n", (unsigned long)(eui64 >> 32), (unsigned long)eui64);
  printf("#hfxo freq=%lu\n", (unsigned long)SL_DEVICE_INIT_HFXO_FREQ);
  rescue_print();
  cmd_report_bootloader();

  ctune_info_t ct;
  ctune_read(&ct);
  ctune_print(&ct);
}

int main(void)
{
  rescue_early();
  sl_system_init();
  rescue_init();
  cmd_init();

  uint32_t last = 0;
  bool first = true;
  while (1) {
    rescue_poll();
    sl_system_process_action();
    cmd_poll();
    uint32_t now = sl_sleeptimer_get_tick_count();
    if (first || sl_sleeptimer_tick_to_ms(now - last) >= REPORT_PERIOD_MS) {
      report();
      last = now;
      first = false;
    }
  }
}
