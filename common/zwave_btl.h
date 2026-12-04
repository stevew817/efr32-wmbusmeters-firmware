/*
 * Recognises the Z-Wave Serial API's "enter bootloader" request in the raw
 * UART byte stream, so tools written for the stock Z-Wave firmware
 * (zwave-js' EnterBootloaderRequest, scripts/uart_flash.py --via zwave) can
 * get a stick running our image into the Gecko bootloader too.
 *
 * The request is one fixed frame: SOF 0x01, length 0x03, type REQ 0x00,
 * function 0x27, checksum 0xDB (0xFF ^ 0x03 ^ 0x00 ^ 0x27). The stock
 * firmware ACKs it (0x06) and reboots into the bootloader without a
 * response frame; cmd.c does the same.
 *
 * Only this exact frame matches: no other Serial API frame is understood,
 * and all other binary input is still dropped silently (CLAUDE.md). No SDK
 * dependency, so tests/ can check it on the host.
 *
 * Second trigger, for `npx @zwave-js/flash`: a lone NAK. On opening a port
 * the zwave-js driver sends one NAK (0x15) and then, for about 1 s, watches
 * for the Gecko bootloader's menu ("Gecko Bootloader vX.Y.Z" ... "BL >"),
 * which the bootloader prints by itself when it starts. If it sees it, it
 * flashes over XMODEM; if not, it needs a full Z-Wave controller interview,
 * which we don't emulate. So: a NAK that is the first byte after at least
 * ZWAVE_NAK_QUIET_MS of silence (or the first since boot), followed by
 * ZWAVE_NAK_ALONE_MS of silence, reboots into the bootloader. Nothing is
 * sent back. wmbusmeters' auto-detect probes are multi-byte frames starting
 * with other bytes (A5, C0, FF, 'V', ...), so they never look like this.
 */
#ifndef ZWAVE_BTL_H
#define ZWAVE_BTL_H

#include <stdbool.h>
#include <stdint.h>

#define ZWAVE_ACK 0x06

typedef struct {
  uint8_t matched; /* bytes of the frame matched so far */
} zwave_btl_t;

/* Feed every received byte; true when the byte completes the frame. */
bool zwave_btl_feed(zwave_btl_t *m, uint8_t c);

#define ZWAVE_NAK 0x15
#define ZWAVE_NAK_QUIET_MS 1000u /* silence before the NAK */
#define ZWAVE_NAK_ALONE_MS 200u  /* silence after it */

typedef struct {
  bool any_rx;      /* a byte was received since boot */
  bool pending;     /* a lone-NAK candidate is waiting out ZWAVE_NAK_ALONE_MS */
  uint32_t last_ms; /* when the last byte was received */
  uint32_t nak_ms;  /* when the candidate NAK was received */
} zwave_nak_t;

/* Feed every received byte with a millisecond clock (wrapping is fine).
 * Returns true when the byte starts a candidate: the caller then makes sure
 * zwave_nak_due() is called again ZWAVE_NAK_ALONE_MS later. */
bool zwave_nak_feed(zwave_nak_t *n, uint8_t c, uint32_t now_ms);

/* True once, when a candidate NAK has stood alone for ZWAVE_NAK_ALONE_MS. */
bool zwave_nak_due(zwave_nak_t *n, uint32_t now_ms);

#endif /* ZWAVE_BTL_H */
