/*
 * C1 + T1 reception on one RAIL PHY (radio_settings.radioconf, channel
 * config 0), or S1 on another (channel config 1), with framing done in
 * software. C/T ported from stevew817/wmbus_sniffer_mode_ct_efr32xg23.
 *
 * Every frame that passes its CRCs is printed as protocol v2:
 *   RX:<ts_us>:<rssi_dbm>:<C|T|S>:<A|B>:<hex of the whole frame, CRCs included>
 */
#ifndef WMBUS_RX_H
#define WMBUS_RX_H

#include <stdbool.h>
#include <stdint.h>

#include "rail.h"

#define WMBUS_MODE_C1 0x01u
#define WMBUS_MODE_T1 0x02u
#define WMBUS_MODE_S1 0x04u
#define WMBUS_MODES_SUPPORTED (WMBUS_MODE_C1 | WMBUS_MODE_T1 | WMBUS_MODE_S1)
/* Test only, and on its own (MODES=C2): receive C2 other-to-meter frames
 * on the C transmit PHY (869.525 MHz, 50 kbps), to check another dongle's
 * TX:C / ARM:C over the air. Not in MODES? (no meter sends C2), and frames
 * heard here never trigger ARM:. Printed as mode C. */
#define WMBUS_MODE_C2 0x08u

typedef struct {
  uint32_t ok;          /* frames printed */
  uint32_t crc;         /* CRC failures */
  uint32_t code;        /* invalid 3-of-6 codes (T) */
  uint32_t header;      /* unknown C sync, bad L field, or frame shorter than L implies */
  uint32_t filtered;    /* valid frames in a mode switched off with MODES= */
  uint32_t rail_error;  /* RAIL RX completion errors (frame error, abort, ...) */
  uint32_t overflow;    /* RAIL RX FIFO overflows */
  uint32_t hops;        /* PHY switches while hopping */
  uint32_t hop_held;    /* hops put off because a preamble/frame was in progress */
  uint32_t switch_us_max; /* longest PHY switch, idle to RX, in us */
  uint32_t ms_on[3];    /* time spent on C/T [0], S [1] and C2 [2] since reset, ms */
} wmbus_rx_stats_t;

/* Starts receiving. Call once, after sl_system_init(). */
void wmbus_rx_start(RAIL_Handle_t rail);

/* Prints received frames; call from the main loop. */
void wmbus_rx_process(void);

uint8_t wmbus_rx_get_modes(void);

/* True if the set can be received: any of C1/T1 (one PHY, filtered in
 * software), S1 (the other PHY), or both, by hopping between the PHYs
 * (best effort: C/T frames that start during an S visit are lost). */
bool wmbus_rx_modes_valid(uint8_t modes);

/* Switches PHY when needed. Returns false (and changes nothing) if the set
 * isn't valid or the radio can't be reconfigured. */
bool wmbus_rx_set_modes(uint8_t modes);

/* Hopping dwell times, C/T and S, in ms. */
void wmbus_rx_get_hop(uint16_t *ct_ms, uint16_t *s_ms);
void wmbus_rx_set_hop(uint16_t ct_ms, uint16_t s_ms);

void wmbus_rx_get_stats(wmbus_rx_stats_t *out);
void wmbus_rx_reset_stats(void);

/* How received frames are printed. */
typedef enum {
  WMBUS_RX_OUT_V2,       /* RX:<ts>:<rssi>:<C|T>:<A|B>:<hex>          (default) */
  WMBUS_RX_OUT_NONE,     /* nothing (CUL compat before X01/X21) */
  WMBUS_RX_OUT_CUL,      /* culfw X01: b<hex> / bY<hex>, CRLF */
  WMBUS_RX_OUT_CUL_RSSI, /* culfw X21: as X01 plus LQI and RSSI bytes */
} wmbus_rx_output_t;

void wmbus_rx_set_output(wmbus_rx_output_t out);

/* When on, rejected frames are logged as "#rxerr:<reason>:<mode>:<rssi>:<L>". */
void wmbus_rx_set_debug(bool on);

/* Radio sharing with wmbus_tx.c. Indexes into channelConfigs[], in the order
 * of radio_settings.radioconf. */
typedef enum {
  WMBUS_PHY_CT = 0,    /* C1/T1 receive, 868.95 MHz */
  WMBUS_PHY_S = 1,     /* S1 receive; S2/T2 other-to-meter transmit, 868.3 MHz */
  WMBUS_PHY_C_O2M = 2, /* C2 other-to-meter transmit, 869.525 MHz */
} wmbus_phy_t;

/* Stops receiving (and hopping) and leaves the radio idle on tx_phy. Frames
 * already received are handled first. False if the PHY can't be loaded, in
 * which case receiving goes on. */
bool wmbus_rx_suspend(wmbus_phy_t tx_phy);

/* Back to receiving the current MODES= set. */
void wmbus_rx_resume(void);

RAIL_Handle_t wmbus_rx_rail(void);

/* True while a PHY change is in progress (frames handled from inside it must
 * not change PHY themselves). */
bool wmbus_rx_switching(void);

#endif /* WMBUS_RX_H */
