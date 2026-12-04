/*
 * Transmitting other-to-meter frames (protocol v2):
 *
 *   TX:<link>:<A|B>:<hex>
 *       Sends the frame now. <hex> is the whole frame from the L field on,
 *       block CRCs included, as in an RX: line. The length and CRCs are
 *       checked first, so a frame damaged on the serial line is refused
 *       (CRC). <link>:
 *         C2 (or C)  other-to-meter: 869.525 MHz, 50 kbps NRZ, sync 54 CD / 54 3D
 *         T2 (or T)  other-to-meter: 868.3 MHz, 32.768 kcps Manchester
 *         S2 (or S)  as T2
 *         C1         meter-to-other, as a C1 meter: 868.95 MHz, 100 kbps
 *         T1         meter-to-other, as a T1 meter: 868.95 MHz, 100 kcps
 *                    3-of-6
 *       Frame B only on C links: S and T have no on-air format marker.
 *       C1/T1 are for testing receivers over the air; use made-up addresses.
 *       Reply, when the radio is done: TX:OK:<ts_us> (RAIL time at the start
 *       of the preamble) or TX:ERR:<CRC|DUTY|BADARG|BUSY|RADIO|LATE|
 *       TIMEOUT>.
 *
 *   ARM:<id>:<C|T|S>:<A|B>:<hex>
 *       Sends the frame (<hex> as for TX:) once, as a timed response, after
 *       the next frame from meter <id> (8 hex digits, as wmbusmeters prints it) received in
 *       that mode: C 100 ms, T 2.5 ms, S 3.5 ms after its end (EN 13757-4
 *       response windows), on its other-to-meter link (C2, T2, S2). The
 *       response is scheduled as soon as the frame passes its CRCs, before
 *       its RX: line is printed. Reply OK (or ERR:<reason>) at once, then
 *       TX:OK/TX:ERR when it fires. A new ARM replaces the old one.
 *   ARM?   -> ARM:<id>:<mode> or ARM:NONE
 *   ARM=0  -> OK (disarm)
 *
 *   DUTY?  -> DUTY:<used_ms>/<limit_ms>,<used_ms>/<limit_ms>,<used_ms>/<limit_ms>
 *       Airtime over the last hour in 868.0-868.6, 868.7-869.2 and
 *       869.4-869.65 MHz (duty.c).
 *
 * Every transmission is checked against the EU duty-cycle limits first.
 */
#ifndef WMBUS_TX_H
#define WMBUS_TX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rail.h"

void wmbus_tx_init(void);

/* Handles TX:, ARM:, ARM?, ARM=0 and DUTY?. False if l is none of them. */
bool wmbus_tx_handle(const char *l);

/* Fires an armed response and reports finished transmissions; call from the
 * main loop, right after wmbus_rx_process(). */
void wmbus_tx_process(void);

/* From wmbus_rx.c, main loop: a frame passed its CRCs. end is the RAIL time
 * of its last bit. */
void wmbus_tx_on_frame(char mode, const uint8_t *frame, size_t len, uint32_t end);

/* From the RAIL event handler (interrupt context). */
void wmbus_tx_on_event(RAIL_Handle_t h, RAIL_Events_t events);

#endif /* WMBUS_TX_H */
