/*
 * Protocol v2 commands of the receiver (ID? and BOOTLOADER are in
 * common/cmd.c):
 *   MODES?            -> MODES:<current>:<supported>    e.g. MODES:C1,T1:C1,T1,S1
 *   MODES=C1,T1       -> OK | ERR:UNSUPPORTED | ERR:BADARG
 *                        S1 with C1/T1 hops between the two PHYs (best effort).
 *                        S1M is accepted as S1 (same PHY, shorter preamble).
 *   HOP?              -> HOP:<ct_ms>,<s_ms>   dwell times when hopping
 *   HOP=12,3          -> OK | ERR:BADARG (1..1000 ms each)
 *   STATS?            -> STATS:ok=..,crc=..,code=..,header=..,filtered=..,rail=..,overflow=..
 *   STATS=0           -> OK (counters reset)
 *   DEBUG=0|1         -> OK (log rejected frames as #rxerr lines)
 *   COMPAT=CUL        -> OK, then culfw emulation at 38400 baud (cul_compat.c)
 *   COMPAT=V2         -> OK, then protocol v2 at the board baud
 *   TX:, ARM:, ARM?, ARM=0, DUTY?   transmitting, see wmbus_tx.h
 * C1 and T1 share one PHY, so MODES= filters in software; nothing is lost
 * by listening to both.
 */
#include <stdio.h>
#include <string.h>

#include "cmd.h"
#include "cul_compat.h"
#include "wmbus_rx.h"
#include "wmbus_tx.h"

static void modes_to_str(uint8_t m, char *out, size_t size)
{
  static const struct { uint8_t bit; const char *name; } names[] = {
    { WMBUS_MODE_C1, "C1" }, { WMBUS_MODE_T1, "T1" }, { WMBUS_MODE_S1, "S1" },
    { WMBUS_MODE_C2, "C2" },
  };
  size_t n = 0;
  out[0] = '\0';
  for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
    if (m & names[i].bit) {
      n += (size_t)snprintf(out + n, size - n, "%s%s", n ? "," : "", names[i].name);
    }
  }
}

static void set_modes(const char *arg)
{
  uint8_t m = 0;
  char tmp[64];
  if (strlen(arg) >= sizeof tmp) {
    printf("ERR:BADARG\n");
    return;
  }
  strcpy(tmp, arg);
  for (char *tok = strtok(tmp, ","); tok; tok = strtok(NULL, ",")) {
    if (strcmp(tok, "C1") == 0) {
      m |= WMBUS_MODE_C1;
    } else if (strcmp(tok, "T1") == 0) {
      m |= WMBUS_MODE_T1;
    } else if (strcmp(tok, "S1") == 0 || strcmp(tok, "S1M") == 0) {
      /* One PHY receives both: S1-m only has a shorter preamble. */
      m |= WMBUS_MODE_S1;
    } else if (strcmp(tok, "C2") == 0) {
      m |= WMBUS_MODE_C2; /* test only, alone (wmbus_rx.h) */
    } else if (strcmp(tok, "R2") == 0 || strcmp(tok, "T2") == 0) {
      printf("ERR:UNSUPPORTED\n");
      return;
    } else {
      printf("ERR:BADARG\n");
      return;
    }
  }
  if (m == 0) {
    printf("ERR:BADARG\n");
    return;
  }
  if (!wmbus_rx_modes_valid(m)) {
    printf("ERR:UNSUPPORTED\n");
  } else if (!wmbus_rx_set_modes(m)) {
    printf("ERR:RADIO\n");
  } else {
    printf("OK\n");
  }
}

bool cmd_app_handle(const char *l)
{
  if (cul_compat_active() && cul_compat_handle(l)) {
    return true;
  }
  if (strcmp(l, "COMPAT=CUL") == 0) {
    if (!cul_compat_active()) {
      cul_compat_enter();
    } else {
      printf("OK\r\n");
    }
  } else if (strcmp(l, "COMPAT=V2") == 0) {
    if (cul_compat_active()) {
      cul_compat_leave();
    } else {
      printf("OK\n");
    }
  } else if (strcmp(l, "MODES?") == 0) {
    char cur[24], sup[24];
    modes_to_str(wmbus_rx_get_modes(), cur, sizeof cur);
    modes_to_str(WMBUS_MODES_SUPPORTED, sup, sizeof sup);
    printf("MODES:%s:%s\n", cur, sup);
  } else if (strncmp(l, "MODES=", 6) == 0) {
    set_modes(l + 6);
  } else if (strcmp(l, "STATS?") == 0) {
    wmbus_rx_stats_t s;
    wmbus_rx_get_stats(&s);
    printf("STATS:ok=%lu,crc=%lu,code=%lu,header=%lu,filtered=%lu,rail=%lu,overflow=%lu,"
           "hops=%lu,held=%lu,switch_us=%lu,ms_ct=%lu,ms_s=%lu\n",
           (unsigned long)s.ok, (unsigned long)s.crc, (unsigned long)s.code,
           (unsigned long)s.header, (unsigned long)s.filtered,
           (unsigned long)s.rail_error, (unsigned long)s.overflow,
           (unsigned long)s.hops, (unsigned long)s.hop_held, (unsigned long)s.switch_us_max,
           (unsigned long)s.ms_on[0], (unsigned long)s.ms_on[1]);
  } else if (strcmp(l, "HOP?") == 0) {
    uint16_t ct, s;
    wmbus_rx_get_hop(&ct, &s);
    printf("HOP:%u,%u\n", ct, s);
  } else if (strncmp(l, "HOP=", 4) == 0) {
    unsigned ct, s;
    char end;
    if (sscanf(l + 4, "%u,%u%c", &ct, &s, &end) == 2 && ct >= 1 && ct <= 1000 && s >= 1
        && s <= 1000) {
      wmbus_rx_set_hop((uint16_t)ct, (uint16_t)s);
      printf("OK\n");
    } else {
      printf("ERR:BADARG\n");
    }
  } else if (strcmp(l, "STATS=0") == 0) {
    wmbus_rx_reset_stats();
    printf("OK\n");
  } else if (strcmp(l, "DEBUG=0") == 0 || strcmp(l, "DEBUG=1") == 0) {
    wmbus_rx_set_debug(l[6] == '1');
    printf("OK\n");
  } else if (wmbus_tx_handle(l)) {
    /* transmit commands */
  } else {
    return false;
  }
  return true;
}
