/* Host unit tests for apps/wmbus_efr32/wmbus_frame.c. Run: make -C tests */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wmbus_frame.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static const uint8_t codes[16] = { 0x16, 0x0D, 0x0E, 0x0B, 0x1C, 0x19, 0x1A, 0x13,
                                   0x2C, 0x25, 0x26, 0x23, 0x34, 0x31, 0x32, 0x29 };

/* Independent bit-by-bit 3-of-6 encoder, to check the firmware's. */
static size_t encode3of6(const uint8_t *in, size_t n, uint8_t *out)
{
  size_t bits = 0;
  size_t onair = wmbus_3of6_onair_len(n);
  memset(out, 0, onair);
  for (size_t i = 0; i < n * 2; i++) {
    uint8_t nib = (i % 2) ? (in[i / 2] & 0x0F) : (in[i / 2] >> 4);
    for (int b = 5; b >= 0; b--, bits++) {
      if (codes[nib] >> b & 1) {
        out[bits / 8] |= (uint8_t)(0x80 >> (bits % 8));
      }
    }
  }
  return onair;
}

static void put_crc(uint8_t *block, size_t data_len)
{
  uint16_t c = wmbus_crc16(block, data_len);
  block[data_len] = (uint8_t)(c >> 8);
  block[data_len + 1] = (uint8_t)c;
}

/* Frame A from L-field data without CRCs (data[0] = L). */
static size_t build_frame_a(const uint8_t *data, uint8_t *frame)
{
  size_t n = (size_t)data[0] + 1, in = 10, out = 12;
  memcpy(frame, data, 10);
  put_crc(frame, 10);
  while (in < n) {
    size_t k = n - in > 16 ? 16 : n - in;
    memcpy(frame + out, data + in, k);
    put_crc(frame + out, k);
    in += k;
    out += k + 2;
  }
  return out;
}

/* Frame B from the same (at most 252 bytes). L then counts the CRCs too. */
static size_t build_frame_b(const uint8_t *data, uint8_t *frame)
{
  size_t n = (size_t)data[0] + 1;
  size_t len = n + 2 <= 128 ? n + 2 : n + 4;
  size_t first = len <= 128 ? n : 126;
  memcpy(frame, data, first);
  frame[0] = (uint8_t)(len - 1);
  put_crc(frame, first);
  if (n > first) {
    memcpy(frame + 128, data + first, n - first);
    put_crc(frame + 128, n - first);
  }
  return len;
}

/* Our reference meter (Itron Cyble, 18000056), received on brd4202a on
 * 2026-12-04: block 1 plus the 61 bytes after it, CRCs stripped. */
static const uint8_t cyble[71] = {
  0x46, 0x44, 0x97, 0x26, 0x56, 0x00, 0x00, 0x18, 0x33, 0x07,
  0x72, 0x56, 0x00, 0x00, 0x18, 0x97, 0x26, 0x33, 0x07, 0xEF, 0x00, 0x30, 0x05, 0xF8, 0x89, 0xE0,
  0x6D, 0xC7, 0x47, 0xDF, 0x27, 0xA3, 0x6D, 0x4C, 0x86, 0xB9, 0x64, 0xEB, 0x35, 0xFA, 0x72, 0x38,
  0x5B, 0x6B, 0x34, 0x5E, 0xC0, 0x72, 0xF4, 0xF7, 0x40, 0x49, 0x38, 0x26, 0x9F, 0x4A, 0xEF, 0xC2,
  0xB6, 0xE3, 0x13, 0x2B, 0xF3, 0xAC, 0x24, 0xE0, 0xB6, 0xA7, 0x66, 0x35, 0x4D,
};

static void test_crc(void)
{
  CHECK(wmbus_crc16((const uint8_t *)"123456789", 9) == 0xC2B7); /* CRC-16/EN-13757 check value */
}

static void test_3of6_table(void)
{
  int valid = 0;
  for (int c = 0; c < 64; c++) {
    int n = wmbus_3of6_nibble((uint8_t)c);
    if (n >= 0) {
      valid++;
      CHECK(codes[n] == c);
    }
  }
  CHECK(valid == 16);
  CHECK(wmbus_3of6_nibble(0x15) < 0); /* 010101: preamble, never data */
}

static void test_lengths(void)
{
  CHECK(wmbus_frame_a_len(8) == 0);
  CHECK(wmbus_frame_a_len(9) == 12);       /* block 1 only */
  CHECK(wmbus_frame_a_len(10) == 15);      /* block 1 + 1 byte + CRC */
  CHECK(wmbus_frame_a_len(25) == 30);      /* exactly one full block */
  CHECK(wmbus_frame_a_len(0x46) == 81);    /* the Cyble telegram */
  CHECK(wmbus_frame_a_len(255) == 290);
  CHECK(wmbus_3of6_onair_len(290) == WMBUS_FRAME_MAX_ONAIR_LEN);
  CHECK(wmbus_3of6_onair_len(81) == 122);
  CHECK(wmbus_frame_b_len(10) == 0);
  CHECK(wmbus_frame_b_len(11) == 12);
  CHECK(wmbus_frame_b_len(127) == 128);
  CHECK(wmbus_frame_b_len(128) == 0);
  CHECK(wmbus_frame_b_len(255) == 256);
}

static void test_cyble_t1(void)
{
  uint8_t frame[WMBUS_FRAME_MAX_LEN], air[WMBUS_FRAME_MAX_ONAIR_LEN];
  size_t len = build_frame_a(cyble, frame);
  CHECK(len == 81);
  CHECK(wmbus_frame_a_crc_ok(frame, len));

  size_t onair = encode3of6(frame, len, air);
  CHECK(onair == 122);
  CHECK(wmbus_3of6_decode(air, air, len)); /* in place, as on target */
  CHECK(memcmp(air, frame, len) == 0);

  /* Any single bit error must be caught. */
  int missed = 0;
  for (size_t bit = 0; bit < len * 8; bit++) {
    frame[bit / 8] ^= (uint8_t)(0x80 >> (bit % 8));
    if (wmbus_frame_a_crc_ok(frame, len) && bit / 8 != 0) {
      missed++; /* flips in L change the expected length instead */
    }
    frame[bit / 8] ^= (uint8_t)(0x80 >> (bit % 8));
  }
  CHECK(missed == 0);

  /* An invalid 3-of-6 code is reported. */
  encode3of6(frame, len, air);
  air[40] ^= 0x01;
  uint8_t out[WMBUS_FRAME_MAX_LEN];
  bool ok = wmbus_3of6_decode(air, out, len);
  CHECK(!ok || memcmp(out, frame, len) != 0);
}

static void test_frame_b(void)
{
  uint8_t f[256];
  for (int i = 0; i < 256; i++) {
    f[i] = (uint8_t)(i * 7 + 3);
  }
  /* Short: one block, CRC in the last two bytes. */
  f[0] = 60;
  put_crc(f, 59);
  CHECK(wmbus_frame_b_crc_ok(f, 61));
  CHECK(!wmbus_frame_b_crc_ok(f, 63)); /* the sniffer's 1 + L + 2 */
  f[30] ^= 1;
  CHECK(!wmbus_frame_b_crc_ok(f, 61));

  /* Long: CRC at 126 over 0..125, block 3 from 128 with its own CRC. */
  for (int i = 0; i < 256; i++) {
    f[i] = (uint8_t)(i * 13 + 1);
  }
  f[0] = 200;
  put_crc(f, 126);
  put_crc(f + 128, 201 - 128 - 2);
  CHECK(wmbus_frame_b_crc_ok(f, 201));
  f[150] ^= 0x10;
  CHECK(!wmbus_frame_b_crc_ok(f, 201));
}

/* Every length, as the host sends them in TX: and ARM:. A frame that lost
 * bytes on the serial line must not pass, not even whole blocks. */
static void test_whole_frames(void)
{
  uint8_t data[256], out[WMBUS_FRAME_MAX_LEN];
  for (size_t n = 10; n <= 256; n++) {
    for (size_t i = 0; i < n; i++) {
      data[i] = (uint8_t)(i * 37 + n);
    }
    data[0] = (uint8_t)(n - 1);
    size_t a = build_frame_a(data, out);
    CHECK(a == wmbus_frame_a_len(out[0]) && wmbus_frame_a_crc_ok(out, a));
    for (size_t cut = 0; cut < a; cut++) {
      CHECK(!wmbus_frame_a_crc_ok(out, cut));
    }
    if (n > 252) {
      continue;
    }
    size_t b = build_frame_b(data, out);
    CHECK(b == wmbus_frame_b_len(out[0]) && wmbus_frame_b_crc_ok(out, b));
    for (size_t cut = 0; cut < b; cut++) {
      CHECK(!wmbus_frame_b_crc_ok(out, cut));
    }
  }
}

/* The firmware encoder (T1 transmit) against the bit-by-bit one and the
 * decoder, for every length up to a full frame. */
static void test_3of6_encode(void)
{
  uint8_t in[300], a[460], b[460], back[300];
  for (size_t i = 0; i < sizeof in; i++) {
    in[i] = (uint8_t)(i * 37 + 11);
  }
  for (size_t n = 1; n <= sizeof in; n++) {
    size_t la = wmbus_3of6_encode(in, n, a);
    size_t lb = encode3of6(in, n, b);
    CHECK(la == lb);
    if (n % 2) {
      CHECK((a[la - 1] & 0x0F) == 0x05); /* 0101 padding */
      a[la - 1] &= 0xF0;
    }
    CHECK(memcmp(a, b, la) == 0);
    CHECK(wmbus_3of6_decode(b, back, n));
    CHECK(memcmp(back, in, n) == 0);
  }
}

int main(void)
{
  test_3of6_encode();
  test_whole_frames();
  test_crc();
  test_3of6_table();
  test_lengths();
  test_cyble_t1();
  test_frame_b();
  printf("%s (%d failures)\n", failures ? "FAILED" : "ok", failures);
  return failures ? 1 : 0;
}
