#include "zwave_btl.h"

static const uint8_t frame[] = { 0x01, 0x03, 0x00, 0x27, 0xDB };

bool zwave_btl_feed(zwave_btl_t *m, uint8_t c)
{
  if (c == frame[m->matched]) {
    if (++m->matched == sizeof frame) {
      m->matched = 0;
      return true;
    }
    return false;
  }
  /* Only frame[0] (SOF) can start a new match: no other byte of the frame
   * is 0x01, so restarting here never skips a real start. */
  m->matched = (c == frame[0]) ? 1 : 0;
  return false;
}

bool zwave_nak_feed(zwave_nak_t *n, uint8_t c, uint32_t now_ms)
{
  bool quiet = !n->any_rx || (uint32_t)(now_ms - n->last_ms) >= ZWAVE_NAK_QUIET_MS;
  bool start = false;
  if (n->pending) {
    n->pending = false; /* something followed the NAK: not zwave-js probing */
  } else if (c == ZWAVE_NAK && quiet) {
    n->pending = true;
    n->nak_ms = now_ms;
    start = true;
  }
  n->any_rx = true;
  n->last_ms = now_ms;
  return start;
}

bool zwave_nak_due(zwave_nak_t *n, uint32_t now_ms)
{
  if (n->pending && (uint32_t)(now_ms - n->nak_ms) >= ZWAVE_NAK_ALONE_MS) {
    n->pending = false;
    return true;
  }
  return false;
}
