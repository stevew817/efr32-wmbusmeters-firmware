/*
 * culfw emulation for wmbusmeters' "cul" driver (src/wmbus_cul.cc).
 *
 * What that driver does, and what we answer:
 *   opens the port at 38400 8N1 (hard-coded), so COMPAT=CUL switches the
 *   UART to BOARD_CUL_BAUD (38400, or 0 to keep the board baud when a USB
 *   bridge has its own configured baud; see board.h) after its OK; COMPAT=V2 switches back.
 *   V      -> "V wmbus-efr32 <fw> CUL868-compat"  (detection looks for "CUL")
 *   brc    -> "CMODE"  C1 and T1, as culfw's C mode also takes T frames
 *   brt    -> "TMODE"  T1 only
 *   brs    -> "SMODE"  S1 (switches to the S PHY)
 *   X21    -> report frames with LQI+RSSI; X01 without; X00 stops reporting
 * Frames: "b<hex>" (frame A, C or T) or "bY<hex>" (frame B), CRCs included,
 * then for X21 "<LQI><RSSI>", CRLF. RSSI byte = (dBm + 74) * 2.
 *
 * The built-in commands (ID?, BOOTLOADER) and COMPAT= keep working in CUL
 * mode. The mode is not stored: a reset returns to protocol v2 at the board
 * baud.
 */
#include "cul_compat.h"

#include <stdio.h>
#include <string.h>

#include "board.h"
#include "build_id.h"
#include "em_usart.h"
#include "sl_iostream_usart_vcom_config.h"
#include "sl_udelay.h"
#include "wmbus_rx.h"

static bool active;

/* Lets the reply (already written by the blocking iostream) leave the
 * shift register, then changes the baud. */
static void set_baud(uint32_t baud)
{
  fflush(stdout);
  if (BOARD_CUL_BAUD == 0) {
    return; /* the board keeps one baud for both protocols */
  }
  while (!(USART_StatusGet(SL_IOSTREAM_USART_VCOM_PERIPHERAL) & USART_STATUS_TXC)) {
  }
  sl_udelay_wait(2000); /* host side: let the reply be read before the switch */
  USART_BaudrateAsyncSet(SL_IOSTREAM_USART_VCOM_PERIPHERAL, 0, baud, usartOVS16);
}

void cul_compat_enter(void)
{
  printf("OK\n");
  set_baud(BOARD_CUL_BAUD);
  active = true;
  wmbus_rx_set_output(WMBUS_RX_OUT_NONE); /* culfw reports only after X.. */
}

void cul_compat_leave(void)
{
  printf("OK\r\n");
  set_baud(SL_IOSTREAM_USART_VCOM_BAUDRATE);
  active = false;
  wmbus_rx_set_output(WMBUS_RX_OUT_V2);
}

bool cul_compat_active(void)
{
  return active;
}

bool cul_compat_handle(const char *l)
{
  if (strcmp(l, "V") == 0) {
    printf("V wmbus-efr32 %s CUL868-compat\r\n", BUILD_ID);
  } else if (strcmp(l, "brc") == 0) {
    wmbus_rx_set_modes(WMBUS_MODE_C1 | WMBUS_MODE_T1);
    printf("CMODE\r\n");
  } else if (strcmp(l, "brt") == 0) {
    wmbus_rx_set_modes(WMBUS_MODE_T1);
    printf("TMODE\r\n");
  } else if (strcmp(l, "brs") == 0) {
    wmbus_rx_set_modes(WMBUS_MODE_S1);
    printf("SMODE\r\n");
  } else if (l[0] == 'X' && strlen(l) == 3) {
    /* culfw: second digit 0 = off; high digit bit 1 (X2x) = append RSSI. */
    if (l[2] == '0') {
      wmbus_rx_set_output(WMBUS_RX_OUT_NONE);
    } else {
      wmbus_rx_set_output((l[1] - '0') & 2 ? WMBUS_RX_OUT_CUL_RSSI : WMBUS_RX_OUT_CUL);
    }
  } else {
    return false;
  }
  return true;
}
