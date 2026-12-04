/*
 * Other-to-meter transmission and timed responses. See wmbus_tx.h for the
 * commands.
 *
 * The radio is borrowed from wmbus_rx.c (wmbus_rx_suspend/resume): it is
 * idled on the TX PHY, the frame goes out from a RAIL TX FIFO with a fixed
 * length, and receiving resumes when RAIL reports the transmission done.
 * T2 and S2 use the S PHY (channel config 1; both are 32.768 kcps Manchester
 * at 868.3 MHz), C2 the C O2M PHY (channel config 2), C1 and T1 the receive
 * PHY (channel config 0). The C PHYs send sync 0x543D: the second C sync word
 * (54 CD frame A, 54 3D frame B) is put in front of the frame here, as it is
 * taken off on receive. T1 is 3-of-6 coded here; the 0x543D sync ends in the
 * T sync 0000111101.
 *
 * Duty cycle: the airtime is worked out (conservatively) before every
 * transmission, checked against the band's limit for the last hour and
 * booked as soon as RAIL accepts the transmission (duty.c).
 */
#include "wmbus_tx.h"

#include <stdio.h>
#include <string.h>

#include "duty.h"
#include "sl_sleeptimer.h"
#include "wmbus_frame.h"
#include "wmbus_rx.h"

/* Response delays from the end of the meter's frame to the start of ours,
 * middle of the EN 13757-4 windows: T 2-3 ms, S 3-50 ms, C 99.5-100.5 ms
 * (fast response; the slow one, 1 s, isn't offered). */
#define ARM_DELAY_C_US 100000u
#define ARM_DELAY_T_US 2500u
#define ARM_DELAY_S_US 3500u

/* On the Manchester PHY (T2/S2), RAIL_GetTxTimePreambleStart() counts the
 * 30 preamble and 18 sync chips as bits at the 16.384 kbps data rate, so
 * the preamble start it gives is 48 chips (1465 us) too early. Measured
 * over the air between two dongles (docs/design.md): the
 * reported time came out 1.43-1.49 ms early, while the responses themselves
 * were on time (S 3.56 ms after the frame, from both directions). */
#define S_PREAMBLE_FIX_US ((48u * 1000000u + 16384u) / 32768u)
/* A scheduled transmission needs this much time to set up; later is LATE. */
#define ARM_MIN_LEAD_US 300u
/* Longest frame at 32.768 kcps is ~150 ms; anything past this is lost. */
#define TX_TIMEOUT_US 500000u

/* The links. Occupied bandwidth for the duty limiter: Carson's rule
 * 2 * (deviation + rate / 2), plus 2 * 60 ppm of crystal error:
 *   S2/T2: 2 * (50 + 16.384) kHz + 104 kHz = 237 kHz -> 868.18 - 868.42 MHz
 *   C2:    2 * (25 + 25) kHz     + 104 kHz = 204 kHz -> 869.42 - 869.63 MHz
 *   C1/T1: 2 * (50 + 50) kHz     + 104 kHz = 304 kHz -> 868.80 - 869.10 MHz
 * Airtime: overhead (worst-case preamble + sync) plus units per byte, in
 * symbols (bits or chips) at rate. */
typedef struct {
  const char *name;
  char mode;          /* C, T or S: framing and, for ARM:, the meter's mode */
  wmbus_phy_t phy;
  uint32_t freq_hz;
  uint32_t bw_hz;
  uint32_t rate;      /* symbols per second */
  uint16_t overhead;  /* preamble + sync, symbols */
  uint8_t per_byte;   /* symbols per on-air byte */
  bool c_sync;        /* 54 CD / 54 3D in front of the frame */
  bool three_of_six;  /* T1: 3-of-6 coded */
} link_t;

static const link_t links[] = {
  /* Other-to-meter. */
  { "C2", 'C', WMBUS_PHY_C_O2M, 869525000u, 204000u, 50000u, 38u + 16u, 8u, true, false },
  { "T2", 'T', WMBUS_PHY_S, 868300000u, 237000u, 32768u, 64u + 18u, 16u, false, false },
  { "S2", 'S', WMBUS_PHY_S, 868300000u, 237000u, 32768u, 64u + 18u, 16u, false, false },
  /* Meter-to-other on the receive PHY, as a meter sends: for testing
   * receivers (and wmbusmeters) over the air. */
  { "C1", 'C', WMBUS_PHY_CT, 868950000u, 304000u, 100000u, 32u + 16u, 8u, true, false },
  { "T1", 'T', WMBUS_PHY_CT, 868950000u, 304000u, 100000u, 32u + 16u, 8u, false, true },
};
#define LINK_C2 (&links[0])
#define LINK_T2 (&links[1])
#define LINK_S2 (&links[2])

#define C_SYNC_LEN 2u

typedef enum { ST_IDLE, ST_BUSY } tx_state_t;

typedef struct {
  const link_t *link;
  uint8_t frame[C_SYNC_LEN + WMBUS_FRAME_MAX_ONAIR_LEN];
  uint16_t len;  /* bytes in frame as sent: C sync included, 3-of-6 coded */
} tx_frame_t;

/* RAIL wants a power-of-two FIFO; 512 holds the longest frame. */
static uint8_t fifo[512] __attribute__((aligned(4)));

static volatile tx_state_t state = ST_IDLE;
static volatile bool done;
static volatile RAIL_Events_t done_events;
static volatile RAIL_Time_t done_time;
static uint16_t tx_len;
static wmbus_phy_t tx_phy; /* PHY of the transmission in progress */
static RAIL_Time_t tx_deadline;

static bool armed;
static uint8_t arm_id[4]; /* as on air, little-endian */
static char arm_mode;     /* the meter's mode: C, T or S */
static tx_frame_t arm_frame;
static bool arm_fire;     /* matched while the radio couldn't be switched */
static uint32_t arm_end;  /* end of the meter's frame */
static bool arm_report;   /* print the response delay when done */
static int32_t arm_lead;  /* time left to the scheduled start when it was set up */

static uint64_t uptime_ms(void)
{
  uint64_t ms = 0;
  (void)sl_sleeptimer_tick64_to_ms(sl_sleeptimer_get_tick_count64(), &ms);
  return ms;
}

/* Airtime, rounded up and with 1 ms for the PA ramp and synthesizer. */
static uint32_t airtime_us(const tx_frame_t *f)
{
  const link_t *k = f->link;
  uint64_t num = k->overhead + (uint64_t)k->per_byte * f->len;
  return (uint32_t)((num * 1000000u + k->rate - 1u) / k->rate) + 1000u;
}

static int hexval(char c)
{
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  return -1;
}

/* Parses a whole string of hex, at most max bytes; returns the count or 0. */
static size_t parse_hex(const char *s, uint8_t *out, size_t max)
{
  size_t n = 0;
  while (s[0] && s[1]) {
    int hi = hexval(s[0]), lo = hexval(s[1]);
    if (hi < 0 || lo < 0 || n == max) {
      return 0;
    }
    out[n++] = (uint8_t)(hi << 4 | lo);
    s += 2;
  }
  return s[0] ? 0 : n;
}

/* "C" is C2, "T" T2, "S" S2; otherwise a link name. Advances *s past ':'. */
static const link_t *parse_link(const char **s)
{
  const char *colon = strchr(*s, ':');
  if (!colon) {
    return NULL;
  }
  size_t n = (size_t)(colon - *s);
  const link_t *k = NULL;
  if (n == 1) {
    k = (*s)[0] == 'C' ? LINK_C2 : (*s)[0] == 'T' ? LINK_T2 : (*s)[0] == 'S' ? LINK_S2 : NULL;
  } else {
    for (size_t i = 0; i < sizeof links / sizeof links[0]; i++) {
      if (strlen(links[i].name) == n && strncmp(links[i].name, *s, n) == 0) {
        k = &links[i];
      }
    }
  }
  *s = colon + 1;
  return k;
}

/* "<A|B>:<hex>" on link k -> frame ready for the FIFO. The CRCs in hex are
 * the ones sent on air; checking them here catches errors on the serial line.
 * Returns NULL, or the reason for the ERR reply. */
static const char *build(const link_t *k, const char *arg, tx_frame_t *f)
{
  static uint8_t plain[WMBUS_FRAME_MAX_LEN];
  char format = arg[0];
  /* Frame B only in C mode, where the second sync word (54 3D) tells it
   * apart. S and T carry no format marker, so a receiver reads frame A
   * (EN 13757-4; our own S1 receiver too): B there would only be lost. */
  if (!k || (format != 'A' && format != 'B') || arg[1] != ':'
      || (k->mode != 'C' && format != 'A')) {
    return "BADARG";
  }
  size_t off = k->c_sync ? C_SYNC_LEN : 0;
  uint8_t *out = k->three_of_six ? plain : f->frame + off;
  size_t len = parse_hex(arg + 2, out, WMBUS_FRAME_MAX_LEN);
  if (len == 0) {
    return "BADARG";
  }
  if (!(format == 'A' ? wmbus_frame_a_crc_ok(out, len) : wmbus_frame_b_crc_ok(out, len))) {
    return "CRC";
  }
  if (k->three_of_six) {
    len = wmbus_3of6_encode(plain, len, f->frame);
  }
  if (k->c_sync) {
    f->frame[0] = 0x54;
    f->frame[1] = format == 'A' ? 0xCD : 0x3D;
  }
  f->link = k;
  f->len = (uint16_t)(len + off);
  return NULL;
}

static bool duty_ok(const tx_frame_t *f)
{
  return duty_allow(f->link->freq_hz, f->link->bw_hz, airtime_us(f), uptime_ms());
}

/* Starts f now (when == 0) or at RAIL time when. Prints TX:ERR on failure. */
static bool start(const tx_frame_t *f, bool scheduled, RAIL_Time_t when)
{
  if (state != ST_IDLE) {
    printf("TX:ERR:BUSY\n");
    return false;
  }
  if (!duty_ok(f)) {
    printf("TX:ERR:DUTY\n");
    return false;
  }
  if (!wmbus_rx_suspend(f->link->phy)) {
    printf("TX:ERR:RADIO\n");
    return false;
  }
  RAIL_Handle_t rail = wmbus_rx_rail();
  if (scheduled) {
    arm_lead = (int32_t)(when - RAIL_GetTime());
  }
  if (scheduled && arm_lead < (int32_t)ARM_MIN_LEAD_US) {
    wmbus_rx_resume();
    printf("TX:ERR:LATE\n#arm:lead_us=%ld\n", (long)arm_lead);
    return false;
  }
  memcpy(fifo, f->frame, f->len);
  tx_len = f->len;
  tx_phy = f->link->phy;
  /* SetTxFifo returns the FIFO size it took, not the bytes loaded. */
  if (RAIL_SetTxFifo(rail, fifo, f->len, sizeof fifo) != sizeof fifo
      || RAIL_SetFixedLength(rail, f->len) != f->len) {
    wmbus_rx_resume();
    printf("TX:ERR:RADIO\n");
    return false;
  }
  done = false;
  RAIL_Status_t st;
  if (scheduled) {
    RAIL_ScheduleTxConfig_t cfg = {
      .when = when,
      .mode = RAIL_TIME_ABSOLUTE,
      .txDuringRx = RAIL_SCHEDULED_TX_DURING_RX_ABORT_TX,
    };
    st = RAIL_StartScheduledTx(rail, 0, RAIL_TX_OPTIONS_DEFAULT, &cfg, NULL);
  } else {
    st = RAIL_StartTx(rail, 0, RAIL_TX_OPTIONS_DEFAULT, NULL);
  }
  if (st != RAIL_STATUS_NO_ERROR) {
    wmbus_rx_resume();
    printf("TX:ERR:RADIO\n");
    return false;
  }
  duty_record(f->link->freq_hz, f->link->bw_hz, airtime_us(f), uptime_ms());
  tx_deadline = (scheduled ? when : RAIL_GetTime()) + TX_TIMEOUT_US;
  state = ST_BUSY;
  return true;
}

void wmbus_tx_on_event(RAIL_Handle_t h, RAIL_Events_t events)
{
  if (state != ST_BUSY || done) {
    return;
  }
  RAIL_Time_t t = 0;
  if (events & RAIL_EVENT_TX_PACKET_SENT) {
    if (RAIL_GetTxPacketDetailsAlt(h, false, &t) == RAIL_STATUS_NO_ERROR) {
      (void)RAIL_GetTxTimePreambleStart(h, tx_len, &t);
      if (tx_phy == WMBUS_PHY_S) {
        t += S_PREAMBLE_FIX_US;
      }
    }
  }
  done_time = t;
  done_events = events;
  done = true;
}

static void fire(void)
{
  uint32_t delay = arm_mode == 'C' ? ARM_DELAY_C_US
                   : arm_mode == 'T' ? ARM_DELAY_T_US : ARM_DELAY_S_US;
  arm_report = start(&arm_frame, true, arm_end + delay);
}

void wmbus_tx_on_frame(char mode, const uint8_t *frame, size_t len, uint32_t end)
{
  if (!armed || mode != arm_mode || len < 8 || memcmp(frame + 4, arm_id, sizeof arm_id) != 0) {
    return;
  }
  armed = false;
  arm_end = end;
  if (wmbus_rx_switching()) {
    /* Found while wmbus_rx.c is changing PHY: fire from the main loop. */
    arm_fire = true;
  } else {
    /* Now, before the RX: line is printed: T leaves only 2-3 ms. */
    fire();
  }
}

static void finish(void)
{
  RAIL_Events_t ev = done_events;
  if (ev & RAIL_EVENT_TX_PACKET_SENT) {
    printf("TX:OK:%lu\n", (unsigned long)done_time);
    if (arm_report) {
      printf("#arm:delay_us=%ld,lead_us=%ld\n", (long)(int32_t)(done_time - arm_end),
             (long)arm_lead);
    }
  } else if (ev & RAIL_EVENT_TX_SCHEDULED_TX_MISSED) {
    /* RAIL doesn't send a scheduled TX late. */
    printf("TX:ERR:LATE\n");
  } else {
    printf("TX:ERR:RADIO\n");
  }
  arm_report = false;
  state = ST_IDLE;
  wmbus_rx_resume();
}

void wmbus_tx_process(void)
{
  if (arm_fire) {
    arm_fire = false;
    fire();
  }
  if (state != ST_BUSY) {
    return;
  }
  if (done) {
    finish();
  } else if ((int32_t)(RAIL_GetTime() - tx_deadline) > 0) {
    RAIL_Idle(wmbus_rx_rail(), RAIL_IDLE_ABORT, true);
    arm_report = false;
    state = ST_IDLE;
    wmbus_rx_resume();
    printf("TX:ERR:TIMEOUT\n");
  }
}

static void print_duty(void)
{
  uint64_t now = uptime_ms();
  printf("DUTY:");
  for (int b = 0; b < DUTY_BANDS; b++) {
    printf("%s%lu/%lu", b ? "," : "", (unsigned long)(duty_used_us(b, now) / 1000u),
           (unsigned long)(duty_limit_us(b) / 1000u));
  }
  printf("\n");
}

/* "<8 hex id>:<C|T|S>:<A|B>:<hex>" */
static void arm(const char *arg)
{
  static tx_frame_t f;
  uint8_t id[4];
  if (strlen(arg) < 9 || arg[8] != ':') {
    printf("ERR:BADARG\n");
    return;
  }
  char idhex[9];
  memcpy(idhex, arg, 8);
  idhex[8] = '\0';
  const char *rest = arg + 9;
  char mode = rest[0];
  if (parse_hex(idhex, id, sizeof id) != sizeof id || (mode != 'C' && mode != 'T' && mode != 'S')
      || rest[1] != ':') {
    printf("ERR:BADARG\n");
    return;
  }
  /* The response goes out on the mode's other-to-meter link. */
  const link_t *k = mode == 'C' ? LINK_C2 : mode == 'T' ? LINK_T2 : LINK_S2;
  const char *err = build(k, rest + 2, &f);
  if (err) {
    printf("ERR:%s\n", err);
    return;
  }
  if (!duty_ok(&f)) {
    printf("ERR:DUTY\n");
    return;
  }
  armed = false;
  arm_fire = false;
  for (int i = 0; i < 4; i++) {
    arm_id[i] = id[3 - i]; /* printed big-endian, little-endian on air */
  }
  arm_mode = mode;
  memcpy(&arm_frame, &f, sizeof f);
  armed = true;
  printf("OK\n");
}

bool wmbus_tx_handle(const char *l)
{
  static tx_frame_t f;
  if (strncmp(l, "TX:", 3) == 0) {
    const char *rest = l + 3;
    const link_t *k = parse_link(&rest);
    const char *err = build(k, rest, &f);
    if (err) {
      printf("TX:ERR:%s\n", err);
    } else {
      (void)start(&f, false, 0);
    }
  } else if (strncmp(l, "ARM:", 4) == 0) {
    arm(l + 4);
  } else if (strcmp(l, "ARM?") == 0) {
    if (armed) {
      printf("ARM:%02X%02X%02X%02X:%c\n", arm_id[3], arm_id[2], arm_id[1], arm_id[0],
             arm_mode);
    } else {
      printf("ARM:NONE\n");
    }
  } else if (strcmp(l, "ARM=0") == 0) {
    armed = false;
    arm_fire = false;
    printf("OK\n");
  } else if (strcmp(l, "DUTY?") == 0) {
    print_duty();
  } else {
    return false;
  }
  return true;
}

void wmbus_tx_init(void)
{
  duty_init();
}
