/*
 * C1 + T1 reception. Ported from stevew817/wmbus_sniffer_mode_ct_efr32xg23
 * (app_process.c): the PHY syncs on 0x543D, which ends both the T-mode
 * preamble+sync and the first C-mode sync word. 260 us after sync (at least
 * 24 bits in) a RAIL timer peeks at the first bytes, works out mode, frame
 * format and length from the L field, and sets the packet length.
 *
 * After sync, the buffer holds:
 *   C, frame A: 54 CD L ...      C, frame B: 54 3D L ...
 *   T (always frame A): 3-of-6 coded L ...   (0x54 is never valid 3-of-6)
 *
 * S1 (channel config 1) is Manchester coded with no 3-of-6, so after the
 * sync the buffer holds plain frame A: L C M A ...; the timer only needs L.
 *
 * C1+T1+S1 hops in software (the two PHYs are separate channel configs, so
 * RAIL's own Rx hopping can't be used): dwell on C/T, visit S briefly, and
 * never leave a PHY while a preamble or frame is in progress there (the
 * "hold" set from RAIL events). See docs/design.md.
 *
 * Changes from the sniffer: CRCs are checked (and failures counted, not
 * printed), frame B length per EN 13757-4 (wmbus_frame.c), output is
 * protocol v2 only, modes can be filtered, and the debug printing is behind
 * DEBUG=1.
 */
#include "wmbus_rx.h"

#include <stdio.h>
#include <string.h>

#include "em_core.h"
#include "sl_sleeptimer.h"
#include "wmbus_frame.h"
#include "wmbus_tx.h"

/* Too short to be a frame: ends a packet we can't use quickly. */
#define ABANDON_LEN 6u
/* Bytes of C-mode sync (54 CD / 54 3D) ahead of L. */
#define C_SYNC_LEN 2u
/* Delay from sync detect to the length decision: 24 bits at 100 kbps + margin. */
#define LENGTH_TIMER_US 260u
/* S: one byte (16 chips at 32.768 kcps, 488 us) + margin. */
#define LENGTH_TIMER_S_US 700u
/* C2 (test receive): 3 bytes at 50 kbps are 480 us. */
#define LENGTH_TIMER_C2_US 520u

/* Hopping: how long a preamble or sync keeps us on the current PHY. A
 * preamble with no sync is let go after the PREAMBLE time; a sync holds
 * until the frame completes or the longest frame would have ended. */
#define HOLD_PREAMBLE_CT_US 2000u
#define HOLD_PREAMBLE_S_US  25000u   /* S1 preamble is >= 17 ms */
#define HOLD_FRAME_CT_US    40000u   /* 435 on-air bytes at 100 kbps = 35 ms */
#define HOLD_FRAME_S_US     150000u  /* 290 bytes at 16.384 kbps = 142 ms */

/* Index into channelConfigs[] (rail_config.c, order of radio_settings.radioconf). */
enum phy { PHY_CT = WMBUS_PHY_CT, PHY_S = WMBUS_PHY_S, PHY_C_O2M = WMBUS_PHY_C_O2M };
extern const RAIL_ChannelConfig_t *channelConfigs[];

static RAIL_Handle_t rail;
static volatile bool packet_pending;
static volatile wmbus_rx_stats_t stats;
static uint8_t modes = WMBUS_MODE_C1 | WMBUS_MODE_T1;
static volatile enum phy phy = PHY_CT;
static bool debug;

static bool hopping;
static uint16_t dwell_ms[2] = { 12, 3 }; /* [PHY_CT], [PHY_S]; HOP= */
static sl_sleeptimer_timer_handle_t hop_timer;
static volatile bool hop_due;
static volatile bool hold_active;
static volatile RAIL_Time_t hold_until;
static volatile RAIL_Time_t preamble_at; /* last preamble detect */
static volatile uint32_t preamble_to_sync_us; /* for the frame being received */
static RAIL_Time_t phy_since;   /* when the current PHY started receiving */
static uint32_t phy_us_frac;    /* sub-ms remainder of ms_on accounting */
static bool phy_rx = true;      /* receiving on phy (not idle for a TX) */
static wmbus_rx_output_t output = WMBUS_RX_OUT_V2;
static bool suspended;          /* the radio is lent to wmbus_tx.c */

static uint8_t buf[WMBUS_FRAME_MAX_ONAIR_LEN + C_SYNC_LEN + 16];
/* "RX:" + 10 + ":" + 4 + ":C:A:" + 2 per byte + "\n" */
static char line[32 + 2 * WMBUS_FRAME_MAX_LEN];

static const char *phy_name(enum phy p)
{
  return p == PHY_S ? "S1 868.3 MHz" : p == PHY_C_O2M ? "C2 869.525 MHz (test)" : "C1,T1 868.95 MHz";
}

/* ------------------------------------------------------------------------ */
/* Interrupt context: RAIL events and the length timer                       */
/* ------------------------------------------------------------------------ */

static uint16_t onair_length(const uint8_t *p)
{
  if (phy == PHY_S) {
    size_t len = wmbus_frame_a_len(p[0]);
    return len ? (uint16_t)len : ABANDON_LEN;
  }
  if (p[0] == 0x54) {
    size_t len = 0;
    if (p[1] == 0xCD) {
      len = wmbus_frame_a_len(p[2]);
    } else if (p[1] == 0x3D) {
      len = wmbus_frame_b_len(p[2]);
    }
    return len ? (uint16_t)(len + C_SYNC_LEN) : ABANDON_LEN;
  }
  int hi = wmbus_3of6_nibble(p[0] >> 2);
  int lo = wmbus_3of6_nibble((uint8_t)(((p[0] & 0x03) << 4) | (p[1] >> 4)));
  if (hi < 0 || lo < 0) {
    return ABANDON_LEN;
  }
  size_t len = wmbus_frame_a_len((uint8_t)(hi << 4 | lo));
  return len ? (uint16_t)wmbus_3of6_onair_len(len) : ABANDON_LEN;
}

static void hold_for(uint32_t us)
{
  RAIL_Time_t until = RAIL_GetTime() + us;
  if (!hold_active || (int32_t)(until - hold_until) > 0) {
    hold_until = until;
    hold_active = true;
  }
}

static void length_timer_cb(RAIL_Handle_t h)
{
  uint8_t p[3];
  uint16_t need = phy == PHY_S ? 1 : sizeof p;
  uint16_t n = RAIL_PeekRxPacket(h, RAIL_RX_PACKET_HANDLE_NEWEST, p, need, 0);
  RAIL_SetFixedLength(h, n < need ? ABANDON_LEN : onair_length(p));
}

void sl_rail_util_on_event(RAIL_Handle_t h, RAIL_Events_t events)
{
  if (events & RAIL_EVENT_RX_PREAMBLE_DETECT) {
    preamble_at = RAIL_GetTime();
    hold_for(phy == PHY_S ? HOLD_PREAMBLE_S_US : HOLD_PREAMBLE_CT_US);
  }
  if (events & RAIL_EVENT_RX_SYNC1_DETECT) {
    hold_for(phy == PHY_S ? HOLD_FRAME_S_US : HOLD_FRAME_CT_US);
    preamble_to_sync_us = RAIL_GetTime() - preamble_at;
    /* As in the sniffer: open-ended until the timer sets the real length. */
    RAIL_SetFixedLength(h, 0);
    RAIL_SetTimer(h, phy == PHY_S ? LENGTH_TIMER_S_US
                     : phy == PHY_C_O2M ? LENGTH_TIMER_C2_US : LENGTH_TIMER_US,
                  RAIL_TIME_DELAY,
                  length_timer_cb);
  }
  if (events & RAIL_EVENT_RX_FIFO_OVERFLOW) {
    stats.overflow++;
  }
  if (events & RAIL_EVENTS_RX_COMPLETION) {
    hold_active = false;
    if (events & RAIL_EVENT_RX_PACKET_RECEIVED) {
      RAIL_HoldRxPacket(h);
      packet_pending = true;
    } else {
      stats.rail_error++;
    }
  }
  if (events & (RAIL_EVENTS_TX_COMPLETION | RAIL_EVENT_TX_UNDERFLOW)) {
    wmbus_tx_on_event(h, events);
  }
  if (events & RAIL_EVENT_CAL_NEEDED) {
    RAIL_Calibrate(h, NULL, RAIL_CAL_ALL_PENDING);
  }
}

/* ------------------------------------------------------------------------ */
/* Main loop: decode, check, print                                           */
/* ------------------------------------------------------------------------ */

static void reject(volatile uint32_t *counter, const char *why, char mode, int8_t rssi, int l)
{
  (*counter)++;
  if (debug) {
    printf("#rxerr:%s:%c:%d:%d\n", why, mode, rssi, l);
  }
}

/* culfw RSSI byte, as wmbusmeters decodes it (CC1101: dBm = raw/2 - 74). */
static uint8_t cul_rssi_raw(int8_t dbm)
{
  int raw = (dbm + 74) * 2;
  return (uint8_t)(int8_t)(raw < -128 ? -128 : raw > 127 ? 127 : raw);
}

static void print_frame(uint32_t ts, int8_t rssi, char mode, char format,
                        const uint8_t *f, size_t len)
{
  static const char hex[] = "0123456789ABCDEF";
  int n;
  switch (output) {
    case WMBUS_RX_OUT_V2:
      n = snprintf(line, sizeof line, "RX:%lu:%d:%c:%c:", (unsigned long)ts, rssi, mode, format);
      break;
    case WMBUS_RX_OUT_CUL:
    case WMBUS_RX_OUT_CUL_RSSI:
      /* culfw marks frame B with "Y"; frame A (C or T) is just "b". */
      n = snprintf(line, sizeof line, format == 'B' ? "bY" : "b");
      break;
    default:
      return;
  }
  for (size_t i = 0; i < len; i++) {
    line[n++] = hex[f[i] >> 4];
    line[n++] = hex[f[i] & 0x0F];
  }
  if (output == WMBUS_RX_OUT_V2) {
    line[n++] = '\n';
  } else {
    if (output == WMBUS_RX_OUT_CUL_RSSI) {
      uint8_t r = cul_rssi_raw(rssi);
      line[n++] = '0'; /* LQI 0: wmbusmeters only logs it */
      line[n++] = '0';
      line[n++] = hex[r >> 4];
      line[n++] = hex[r & 0x0F];
    }
    line[n++] = '\r';
    line[n++] = '\n';
  }
  fwrite(line, 1, (size_t)n, stdout);
}

static void handle_packet(enum phy rx_phy, uint8_t *p, size_t n, uint32_t ts, uint32_t end,
                          int8_t rssi)
{
  const uint8_t *frame;
  size_t len;
  char mode, format;

  if (rx_phy == PHY_S) {
    mode = 'S';
    format = 'A';
    frame = p;
    len = n ? wmbus_frame_a_len(p[0]) : 0;
    if (len == 0 || n < len) {
      reject(&stats.header, "len", mode, rssi, n ? p[0] : -1);
      return;
    }
  } else if (n >= C_SYNC_LEN + 1 && p[0] == 0x54) {
    mode = 'C';
    if (p[1] != 0xCD && p[1] != 0x3D) {
      reject(&stats.header, "csync", mode, rssi, -1);
      return;
    }
    format = p[1] == 0xCD ? 'A' : 'B';
    frame = p + C_SYNC_LEN;
    len = format == 'A' ? wmbus_frame_a_len(frame[0]) : wmbus_frame_b_len(frame[0]);
    if (len == 0 || n < len + C_SYNC_LEN) {
      reject(&stats.header, "len", mode, rssi, frame[0]);
      return;
    }
  } else {
    mode = 'T';
    format = 'A';
    uint8_t l;
    if (n < 2 || !wmbus_3of6_decode(p, &l, 1)) {
      reject(&stats.code, "3of6", mode, rssi, -1);
      return;
    }
    len = wmbus_frame_a_len(l);
    if (len == 0 || n < wmbus_3of6_onair_len(len)) {
      reject(&stats.header, "len", mode, rssi, l);
      return;
    }
    if (!wmbus_3of6_decode(p, p, len)) {
      reject(&stats.code, "3of6", mode, rssi, l);
      return;
    }
    frame = p;
  }

  bool crc_ok = format == 'A' ? wmbus_frame_a_crc_ok(frame, len) : wmbus_frame_b_crc_ok(frame, len);
  if (!crc_ok) {
    reject(&stats.crc, "crc", mode, rssi, frame[0]);
    return;
  }
  uint8_t bit = rx_phy == PHY_C_O2M ? WMBUS_MODE_C2
                : mode == 'C'        ? WMBUS_MODE_C1
                : mode == 'T'        ? WMBUS_MODE_T1
                                     : WMBUS_MODE_S1;
  if (!(modes & bit)) {
    stats.filtered++;
    return;
  }
  stats.ok++;
  /* Before printing (an RX: line takes up to 25 ms at 115200): a timed
   * response (ARM:) is scheduled right here, as T allows only 2-3 ms. */
  if (rx_phy != PHY_C_O2M) { /* C2 is other-to-meter: not a meter to answer */
    wmbus_tx_on_frame(mode, frame, len, end);
  }
  if (debug) {
    /* Preamble detect to sync: how much preamble we saw (debugging hopping). */
    printf("#pre:%c:%lu\n", mode, (unsigned long)preamble_to_sync_us);
  }
  print_frame(ts, rssi, mode, format, frame, len);
}

static void drain(void)
{
  /* wmbus_tx_on_frame() may switch PHY from inside handle_packet, and
   * switch_phy() drains: the outer drain carries on instead. */
  static bool draining;
  if (draining || !packet_pending) {
    return;
  }
  draining = true;
  packet_pending = false;
  /* Packets held now came in on this PHY, even if it changes while they are
   * handled. */
  enum phy rx_phy = phy;

  RAIL_RxPacketInfo_t info;
  RAIL_RxPacketHandle_t h = RAIL_GetRxPacketInfo(rail, RAIL_RX_PACKET_HANDLE_OLDEST_COMPLETE, &info);
  while (h != RAIL_RX_PACKET_HANDLE_INVALID) {
    RAIL_RxPacketDetails_t details;
    details.timeReceived.totalPacketBytes = info.packetBytes;
    details.timeReceived.timePosition = RAIL_PACKET_TIME_AT_SYNC_END;
    RAIL_GetRxPacketDetails(rail, h, &details);
    uint32_t ts = details.timeReceived.packetTime;
    details.timeReceived.totalPacketBytes = info.packetBytes;
    details.timeReceived.timePosition = RAIL_PACKET_TIME_AT_PACKET_END;
    RAIL_GetRxPacketDetails(rail, h, &details);
    uint32_t end = details.timeReceived.packetTime;

    size_t n = info.packetBytes;
    bool fits = n <= sizeof buf;
    if (fits) {
      RAIL_CopyRxPacket(buf, &info);
    }
    RAIL_ReleaseRxPacket(rail, h);

    if (fits) {
      handle_packet(rx_phy, buf, n, ts, end, details.rssi);
    } else {
      reject(&stats.header, "big", '?', details.rssi, -1);
    }
    h = RAIL_GetRxPacketInfo(rail, RAIL_RX_PACKET_HANDLE_OLDEST_COMPLETE, &info);
  }
  draining = false;
}

/* ------------------------------------------------------------------------ */
/* PHY switching and hopping (main loop)                                     */
/* ------------------------------------------------------------------------ */

/* Moves the radio to another PHY and, if start_rx, receives on it. With
 * start_rx false the radio is left idle (for wmbus_tx.c). */
/* Books the receive time on the current PHY up to now (STATS ms_ct/ms_s). */
static void account(RAIL_Time_t now)
{
  if (phy_rx) {
    uint32_t on = now - phy_since + phy_us_frac;
    stats.ms_on[phy] += on / 1000u;
    phy_us_frac = on % 1000u;
  }
  phy_since = now;
}

static bool switching;

static bool switch_phy_inner(enum phy want, bool start_rx);

static bool switch_phy(enum phy want, bool start_rx)
{
  switching = true;
  bool ok = switch_phy_inner(want, start_rx);
  switching = false;
  return ok;
}

bool wmbus_rx_switching(void)
{
  return switching;
}

static bool switch_phy_inner(enum phy want, bool start_rx)
{
  if (want == phy) {
    if (!start_rx) {
      account(RAIL_GetTime());
      phy_rx = false;
      RAIL_Idle(rail, RAIL_IDLE_ABORT, true);
      drain();
    }
    return true;
  }
  enum phy from = phy;
  RAIL_Time_t t0 = RAIL_GetTime();
  account(t0);
  RAIL_Idle(rail, RAIL_IDLE_ABORT, true);
  drain(); /* packets are classified by the PHY they came in on */
  /* Returns the config's first channel (0 for both), not a status. */
  (void)RAIL_ConfigChannels(rail, channelConfigs[want], NULL);
  bool ok = RAIL_IsValidChannel(rail, 0) == RAIL_STATUS_NO_ERROR;
  if (!ok) {
    (void)RAIL_ConfigChannels(rail, channelConfigs[phy], NULL);
  } else {
    phy = want;
  }
  hold_active = false;
  phy_rx = start_rx;
  if (start_rx) {
    RAIL_StartRx(rail, 0, NULL);
  }
  phy_since = RAIL_GetTime();
  uint32_t us = phy_since - t0;
  if (us > stats.switch_us_max) {
    stats.switch_us_max = us;
  }
  if (debug) {
    printf("#switch:%d>%d:%s:%lu\n", (int)from, (int)want, ok ? "ok" : "fail", (unsigned long)us);
  }
  return ok;
}

static void hop_timer_cb(sl_sleeptimer_timer_handle_t *t, void *data)
{
  (void)t;
  (void)data;
  hop_due = true;
}

static void hop_schedule(uint32_t ms)
{
  sl_sleeptimer_stop_timer(&hop_timer);
  sl_sleeptimer_start_timer_ms(&hop_timer, ms ? ms : 1, hop_timer_cb, NULL, 0, 0);
}

static void hop_step(void)
{
  CORE_DECLARE_IRQ_STATE;
  CORE_ENTER_ATOMIC();
  int32_t left = hold_active ? (int32_t)(hold_until - RAIL_GetTime()) : 0;
  if (left <= 0) {
    hold_active = false;
  }
  CORE_EXIT_ATOMIC();
  if (left > 0) {
    /* Something is coming in on this PHY: look again when it should be done. */
    stats.hop_held++;
    hop_schedule((uint32_t)left / 1000u + 1u);
    return;
  }
  enum phy next = phy == PHY_CT ? PHY_S : PHY_CT;
  if (switch_phy(next, true)) {
    stats.hops++;
  }
  hop_schedule(dwell_ms[phy]);
}

void wmbus_rx_process(void)
{
  drain();
  if (hopping && hop_due && !suspended) {
    hop_due = false;
    hop_step();
  }
}

void wmbus_rx_start(RAIL_Handle_t h)
{
  rail = h;
  RAIL_Idle(rail, RAIL_IDLE, true);
  /* Load every PHY once: the first PHY change after boot runs a one-time
   * calibration (~146 ms on the ZGM130S), which would otherwise land on the
   * first timed response (ARM:) and miss its window. */
  RAIL_Time_t t0 = RAIL_GetTime();
  switch_phy(PHY_S, false);
  switch_phy(PHY_C_O2M, false);
  switch_phy(PHY_CT, false);
  printf("#rx warm-up %lu us\n", (unsigned long)(RAIL_GetTime() - t0));
  memset((void *)&stats, 0, sizeof stats);
  RAIL_StartRx(rail, 0, NULL);
  phy_rx = true;
  phy_since = RAIL_GetTime();
  printf("#rx %s\n", phy_name(phy));
}

uint8_t wmbus_rx_get_modes(void)
{
  return modes;
}

bool wmbus_rx_modes_valid(uint8_t m)
{
  if (m == WMBUS_MODE_C2) {
    return true;
  }
  if (m == 0 || (m & ~WMBUS_MODES_SUPPORTED)) {
    return false;
  }
  return true;
}

static void print_rx_state(void)
{
  if (hopping) {
    printf("#rx C1,T1 868.95 MHz %u ms + S1 868.3 MHz %u ms, hopping\n",
           dwell_ms[PHY_CT], dwell_ms[PHY_S]);
  } else {
    printf("#rx %s\n", phy_name(phy));
  }
}

bool wmbus_rx_set_modes(uint8_t m)
{
  if (!wmbus_rx_modes_valid(m)) {
    return false;
  }
  bool ct = (m & (WMBUS_MODE_C1 | WMBUS_MODE_T1)) != 0;
  bool hop = ct && (m & WMBUS_MODE_S1);
  enum phy want = m == WMBUS_MODE_C2 ? PHY_C_O2M : ct ? PHY_CT : PHY_S;
  bool changed = hop != hopping || want != phy;

  if (suspended) {
    /* Applied by wmbus_rx_resume() when the transmission is done. */
    modes = m;
    hopping = hop;
    return true;
  }
  hopping = false;
  sl_sleeptimer_stop_timer(&hop_timer);
  hop_due = false;
  if (!switch_phy(want, true)) {
    return false;
  }
  modes = m;
  hopping = hop;
  if (hopping) {
    hop_schedule(dwell_ms[PHY_CT]);
  }
  if (changed) {
    print_rx_state();
  }
  return true;
}

void wmbus_rx_get_hop(uint16_t *ct_ms, uint16_t *s_ms)
{
  *ct_ms = dwell_ms[PHY_CT];
  *s_ms = dwell_ms[PHY_S];
}

void wmbus_rx_set_hop(uint16_t ct_ms, uint16_t s_ms)
{
  dwell_ms[PHY_CT] = ct_ms;
  dwell_ms[PHY_S] = s_ms;
  if (hopping) {
    print_rx_state();
  }
}

void wmbus_rx_get_stats(wmbus_rx_stats_t *out)
{
  CORE_DECLARE_IRQ_STATE;
  CORE_ENTER_ATOMIC();
  memcpy(out, (const void *)&stats, sizeof *out);
  if (phy_rx) {
    out->ms_on[phy] += (RAIL_GetTime() - phy_since + phy_us_frac) / 1000u;
  }
  CORE_EXIT_ATOMIC();
}

void wmbus_rx_reset_stats(void)
{
  CORE_DECLARE_IRQ_STATE;
  CORE_ENTER_ATOMIC();
  memset((void *)&stats, 0, sizeof stats);
  phy_since = RAIL_GetTime();
  phy_us_frac = 0;
  CORE_EXIT_ATOMIC();
}

void wmbus_rx_set_output(wmbus_rx_output_t out)
{
  output = out;
}

void wmbus_rx_set_debug(bool on)
{
  debug = on;
}

/* ------------------------------------------------------------------------ */
/* Radio sharing with wmbus_tx.c (main loop)                                 */
/* ------------------------------------------------------------------------ */

bool wmbus_rx_suspend(wmbus_phy_t tx_phy)
{
  sl_sleeptimer_stop_timer(&hop_timer);
  hop_due = false;
  suspended = true;
  if (!switch_phy((enum phy)tx_phy, false)) {
    wmbus_rx_resume();
    return false;
  }
  return true;
}

void wmbus_rx_resume(void)
{
  suspended = false;
  bool ct = (modes & (WMBUS_MODE_C1 | WMBUS_MODE_T1)) != 0;
  enum phy want = modes == WMBUS_MODE_C2 ? PHY_C_O2M : ct ? PHY_CT : PHY_S;
  if (want == phy) {
    RAIL_StartRx(rail, 0, NULL); /* TX was on this PHY (S/T responses) */
    phy_rx = true;
    phy_since = RAIL_GetTime();
  } else if (!switch_phy(want, true)) {
    /* Can't happen with the built-in configs: switch_phy went back to the TX
     * PHY and receives there, which is wrong but recoverable with MODES=. */
    printf("#rx resume failed\n");
  }
  if (hopping) {
    hop_schedule(dwell_ms[phy]);
  }
}

RAIL_Handle_t wmbus_rx_rail(void)
{
  return rail;
}
