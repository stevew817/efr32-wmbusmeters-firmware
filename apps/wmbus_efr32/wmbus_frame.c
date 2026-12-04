#include "wmbus_frame.h"

#include <string.h>

size_t wmbus_frame_a_len(uint8_t l)
{
  if (l < 9) {
    /* Block 1 (L, C, M, A) is 10 bytes, so L >= 9. L = 9 (no CI) is a real
     * frame: about 5/min of them were seen in C mode on the BRD4202A. */
    return 0;
  }
  size_t data = (size_t)l - 9;           /* bytes after block 1 */
  size_t full = data / 16;
  size_t rest = data % 16;
  return 12 + full * 18 + (rest ? rest + 2 : 0);
}

size_t wmbus_frame_b_len(uint8_t l)
{
  /* Smallest useful frame: L C M(2) A(6) CI + CRC = 12 bytes -> L >= 11.
   * L = 128 would split a block CRC across blocks 2 and 3, which can't be. */
  if (l < 11 || l == 128) {
    return 0;
  }
  return (size_t)l + 1;
}

size_t wmbus_3of6_onair_len(size_t n)
{
  return (n * 3 + 1) / 2;
}

int wmbus_3of6_nibble(uint8_t code)
{
  switch (code) {
    case 0x16: return 0x0;
    case 0x0D: return 0x1;
    case 0x0E: return 0x2;
    case 0x0B: return 0x3;
    case 0x1C: return 0x4;
    case 0x19: return 0x5;
    case 0x1A: return 0x6;
    case 0x13: return 0x7;
    case 0x2C: return 0x8;
    case 0x25: return 0x9;
    case 0x26: return 0xA;
    case 0x23: return 0xB;
    case 0x34: return 0xC;
    case 0x31: return 0xD;
    case 0x32: return 0xE;
    case 0x29: return 0xF;
    default:   return -1;
  }
}

bool wmbus_3of6_decode(const uint8_t *in, uint8_t *out, size_t out_len)
{
  /* Each group of 3 input bytes holds four 6-bit codes = 2 output bytes.
   * The group is loaded before anything is written, and group g writes
   * bytes 2g..2g+1 while later groups read from 3g+3 on, so decoding in
   * place (in == out) is safe. */
  for (size_t g = 0; g * 2 < out_len; g++) {
    uint8_t b0 = in[3 * g], b1 = in[3 * g + 1], b2 = 0;
    if (g * 2 + 1 < out_len) {
      b2 = in[3 * g + 2]; /* the last odd byte needs only b0, b1 */
    }
    uint8_t c[4] = {
      (uint8_t)(b0 >> 2),
      (uint8_t)(((b0 & 0x03) << 4) | (b1 >> 4)),
      (uint8_t)(((b1 & 0x0F) << 2) | (b2 >> 6)),
      (uint8_t)(b2 & 0x3F),
    };
    for (int h = 0; h < 2 && g * 2 + h < out_len; h++) {
      int hi = wmbus_3of6_nibble(c[2 * h]);
      int lo = wmbus_3of6_nibble(c[2 * h + 1]);
      if (hi < 0 || lo < 0) {
        return false;
      }
      out[g * 2 + h] = (uint8_t)(hi << 4 | lo);
    }
  }
  return true;
}

size_t wmbus_3of6_encode(const uint8_t *in, size_t n, uint8_t *out)
{
  static const uint8_t code[16] = {
    0x16, 0x0D, 0x0E, 0x0B, 0x1C, 0x19, 0x1A, 0x13,
    0x2C, 0x25, 0x26, 0x23, 0x34, 0x31, 0x32, 0x29,
  };
  size_t len = wmbus_3of6_onair_len(n);
  uint32_t acc = 0;
  unsigned bits = 0;
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    acc = (acc << 12) | (uint32_t)code[in[i] >> 4] << 6 | code[in[i] & 0x0F];
    bits += 12;
    while (bits >= 8) {
      bits -= 8;
      out[o++] = (uint8_t)(acc >> bits);
    }
  }
  if (bits) {
    /* An odd byte count leaves 4 bits: pad with 0101, like a postamble. */
    out[o++] = (uint8_t)((acc << (8 - bits)) | (0x55u >> bits));
  }
  return len;
}

uint16_t wmbus_crc16(const uint8_t *data, size_t len)
{
  uint16_t crc = 0;
  for (size_t i = 0; i < len; i++) {
    crc ^= (uint16_t)data[i] << 8;
    for (int b = 0; b < 8; b++) {
      crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x3D65) : (uint16_t)(crc << 1);
    }
  }
  return (uint16_t)~crc;
}

static bool block_ok(const uint8_t *block, size_t data_len)
{
  uint16_t want = (uint16_t)(block[data_len] << 8) | block[data_len + 1];
  return wmbus_crc16(block, data_len) == want;
}

bool wmbus_frame_a_crc_ok(const uint8_t *frame, size_t len)
{
  if (len < 12 || len != wmbus_frame_a_len(frame[0])) {
    return false;
  }
  if (!block_ok(frame, 10)) {
    return false;
  }
  for (size_t pos = 12; pos < len; ) {
    size_t data = len - pos - 2;
    if (data > 16) {
      data = 16;
    }
    if (!block_ok(frame + pos, data)) {
      return false;
    }
    pos += data + 2;
  }
  return true;
}

bool wmbus_frame_b_crc_ok(const uint8_t *frame, size_t len)
{
  if (len < 12 || len != wmbus_frame_b_len(frame[0])) {
    return false;
  }
  if (len <= 128) {
    return block_ok(frame, len - 2);
  }
  /* Blocks 1+2 are the first 128 bytes (CRC at 126); block 3 is the rest. */
  return block_ok(frame, 126) && block_ok(frame + 128, len - 128 - 2);
}
