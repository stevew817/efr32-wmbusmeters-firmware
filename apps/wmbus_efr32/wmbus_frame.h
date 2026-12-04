/*
 * EN 13757-4 frame helpers for C1/T1 reception: frame lengths, 3-of-6
 * decoding and CRC checking. Pure functions with no SDK dependencies, so
 * tests/ can run them on the host.
 *
 * Ported from stevew817/wmbus_sniffer_mode_ct_efr32xg23 (app_process.c),
 * with these changes:
 *   - Frame B length is L+1 bytes; L counts the CRCs (the sniffer added 2
 *     more, which matches wmbusmeters' trimCRCsFrameFormatB only for L > 128);
 *   - CRCs are checked (the sniffer left this as a TODO).
 */
#ifndef WMBUS_FRAME_H
#define WMBUS_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Largest frame on air: frame A with L=255, 3-of-6 encoded. */
#define WMBUS_FRAME_MAX_LEN       290u
#define WMBUS_FRAME_MAX_ONAIR_LEN 435u

/* Frame format A: L counts the bytes after L, excluding CRCs. Returns the
 * frame length including all CRCs, or 0 if L is too small. */
size_t wmbus_frame_a_len(uint8_t l);

/* Frame format B: L counts the bytes after L, including CRCs. Returns the
 * frame length (L+1), or 0 if L is invalid. */
size_t wmbus_frame_b_len(uint8_t l);

/* On-air length of n bytes in 3-of-6 coding (12 bits per byte), rounded up. */
size_t wmbus_3of6_onair_len(size_t n);

/* One 6-bit 3-of-6 code to its nibble, or -1 if not a valid code. */
int wmbus_3of6_nibble(uint8_t code);

/* Decodes out_len bytes from in (which must hold wmbus_3of6_onair_len(out_len)
 * bytes). in and out may be the same buffer. Returns false on an invalid code. */
bool wmbus_3of6_decode(const uint8_t *in, uint8_t *out, size_t out_len);

/* Encodes n bytes into wmbus_3of6_onair_len(n) bytes (an odd n is padded
 * with 0101). Returns the encoded length. in and out must not overlap. */
size_t wmbus_3of6_encode(const uint8_t *in, size_t n, uint8_t *out);

/* CRC-16/EN-13757: poly 0x3D65, init 0, output inverted, big-endian on air. */
uint16_t wmbus_crc16(const uint8_t *data, size_t len);

/* Check every block CRC of a whole frame (L byte first, CRCs included).
 * len must be the length the L field implies. */
bool wmbus_frame_a_crc_ok(const uint8_t *frame, size_t len);
bool wmbus_frame_b_crc_ok(const uint8_t *frame, size_t len);

#endif /* WMBUS_FRAME_H */
