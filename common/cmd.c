#include "cmd.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "btl_interface.h"
#include "build_id.h"
#include "ctune.h"
#include "em_system.h"
#include "rescue.h"
#include "zwave_btl.h"
#include "sl_component_catalog.h"
#include "sl_iostream.h"
#include "sl_iostream_init_usart_instances.h"
#include "sl_iostream_uart.h"
#include "sl_sleeptimer.h"
#include "sl_udelay.h"

/* "ARM:<id>:C:A:" plus 290 bytes of hex is 597 characters (wmbus_tx.h). */
#define CMD_LINE_MAX 600

static char line[CMD_LINE_MAX];
static size_t line_len;
static bool line_bad; /* binary byte or overflow seen: drop until newline */
static zwave_btl_t zwave_req;
static zwave_nak_t zwave_nak;
static sl_sleeptimer_timer_handle_t nak_timer;

static uint32_t now_ms(void)
{
  uint64_t ms = 0;
  (void)sl_sleeptimer_tick64_to_ms(sl_sleeptimer_get_tick_count64(), &ms);
  return (uint32_t)ms;
}

static void nak_timer_cb(sl_sleeptimer_timer_handle_t *t, void *data)
{
  (void)t;
  (void)data;
  /* Nothing: the interrupt wakes the main loop, and cmd_poll() decides. */
}

void cmd_init(void)
{
#if defined(SL_CATALOG_KERNEL_PRESENT)
  /* Bare-metal UART reads never block; with an RTOS they do by default. */
  sl_iostream_uart_set_read_block(sl_iostream_uart_vcom_handle, false);
#endif
}

/* True if the installed Gecko bootloader can take an image over a serial
 * line (UART XMODEM, BGAPI, ...). An OTA/storage-only bootloader (as on the
 * BRD4202A dev kit) would just boot the application again. */
static bool bootloader_has_uart(BootloaderInformation_t *info)
{
  bootloader_getInfo(info);
  return info->type == SL_BOOTLOADER
         && (info->capabilities & BOOTLOADER_CAPABILITY_COMMUNICATION) != 0;
}

void cmd_report_bootloader(void)
{
  BootloaderInformation_t info;
  bool uart = bootloader_has_uart(&info);
  if (info.type != SL_BOOTLOADER) {
    printf("#bootloader none\n");
    return;
  }
  printf("#bootloader version=%lu.%lu.%lu caps=0x%08lx uart=%s\n",
         (unsigned long)(info.version >> 24), (unsigned long)((info.version >> 16) & 0xff),
         (unsigned long)(info.version & 0xffff), (unsigned long)info.capabilities,
         uart ? "yes" : "no");
}

__attribute__((weak)) bool cmd_app_handle(const char *line)
{
  (void)line;
  return false;
}

/* ID:wmbus-efr32:2:<fw>:<board>:<chip>:<eui64>[:CTUNE_MISSING]
 * The last field appears only when the board's CTUNE calibration is absent
 * (hard rule: never fall back to the default CTUNE silently). */
static void print_id(void)
{
  ctune_info_t ct;
  ctune_read(&ct);
  uint64_t eui64 = SYSTEM_GetUnique();
  printf("ID:wmbus-efr32:2:%s:%s:%s:%08lx%08lx%s\n", BUILD_ID, BOARD_NAME, BOARD_CHIP,
         (unsigned long)(eui64 >> 32), (unsigned long)eui64,
         ct.found ? "" : ":CTUNE_MISSING");
}

/* The Z-Wave Serial API's enter-bootloader request, or zwave-js' lone
 * start-up NAK (zwave_btl.h): reboot as BOOTLOADER does. The request is
 * ACKed like the stock firmware does; the NAK gets no answer. */
static void zwave_bootloader_request(bool ack)
{
  BootloaderInformation_t info;
  if (!bootloader_has_uart(&info)) {
    printf("#zwave: enter-bootloader request ignored, no UART bootloader\n");
    return;
  }
  fflush(stdout);
  if (ack) {
    const char a = ZWAVE_ACK;
    sl_iostream_write(sl_iostream_vcom_handle, &a, 1);
  }
  sl_udelay_wait(20000); /* let the USART drain */
  rescue_reboot_to_bootloader(); /* stops the watchdog first */
}

static void handle_line(const char *l)
{
  /* Built-in commands first, so an app can never shadow BOOTLOADER. */
  if (strcmp(l, "ID?") == 0) {
    print_id();
  } else if (strcmp(l, "BOOTLOADER") == 0) {
    BootloaderInformation_t info;
    if (!bootloader_has_uart(&info)) {
      /* Rebooting would only come back here; tell the host instead. */
      printf("ERR:NO_UART_BOOTLOADER\n");
      return;
    }
    printf("OK\n");
    fflush(stdout);
    sl_udelay_wait(20000); /* let the USART drain */
    rescue_reboot_to_bootloader(); /* stops the watchdog first */
  } else if (strcmp(l, "HANG") == 0) {
    /* Test of the rescue path: stop feeding the watchdog (rescue.h). */
    rescue_hang();
  } else if (cmd_app_handle(l)) {
    /* handled by the app */
  } else {
    printf("ERR:UNKNOWN\n");
  }
}

void cmd_poll(void)
{
  char buf[32];
  size_t n = 0;

  while (sl_iostream_read(sl_iostream_vcom_handle, buf, sizeof buf, &n) == SL_STATUS_OK && n > 0) {
    for (size_t i = 0; i < n; i++) {
      char c = buf[i];
      if (zwave_btl_feed(&zwave_req, (uint8_t)c)) {
        zwave_bootloader_request(true);
      }
      if (zwave_nak_feed(&zwave_nak, (uint8_t)c, now_ms())) {
        /* Wake the loop when the NAK has stood alone long enough: zwave-js
         * gives the bootloader menu about 1 s to appear. */
        sl_sleeptimer_start_timer_ms(&nak_timer, ZWAVE_NAK_ALONE_MS + 5u, nak_timer_cb, NULL, 0, 0);
      }
      if (c == '\n' || c == '\r') {
        if (!line_bad && line_len > 0) {
          line[line_len] = '\0';
          handle_line(line);
        }
        line_len = 0;
        line_bad = false;
      } else if (c < 0x20 || c > 0x7e || line_len >= CMD_LINE_MAX - 1) {
        line_bad = true;
      } else if (!line_bad) {
        line[line_len++] = c;
      }
    }
  }

  if (zwave_nak_due(&zwave_nak, now_ms())) {
    zwave_bootloader_request(false);
  }
}
