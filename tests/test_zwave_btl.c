/* Host test for common/zwave_btl.c: the Z-Wave enter-bootloader frame
 * matcher. AI-assisted: written with Claude Code. */
#include <stdio.h>
#include <string.h>

#include "zwave_btl.h"

static int failures;

static int count(const unsigned char *in, size_t n)
{
  zwave_btl_t m = { 0 };
  int hits = 0;
  for (size_t i = 0; i < n; i++) {
    hits += zwave_btl_feed(&m, in[i]);
  }
  return hits;
}

#define CHECK(name, in, want)                                              \
  do {                                                                     \
    int got = count(in, sizeof in);                                        \
    if (got != (want)) {                                                   \
      printf("FAIL %s: %d matches, want %d\n", name, got, want);           \
      failures++;                                                          \
    }                                                                      \
  } while (0)

int main(void)
{
  static const unsigned char exact[] = { 0x01, 0x03, 0x00, 0x27, 0xDB };
  /* NAK first, as hosts send it, and a leading SOF. */
  static const unsigned char after_nak[] = { 0x15, 0x01, 0x01, 0x03, 0x00, 0x27, 0xDB };
  /* A broken frame followed by a good one. */
  static const unsigned char restart[] = { 0x01, 0x03, 0x00, 0x01, 0x03, 0x00, 0x27, 0xDB };
  /* Wrong checksum, other function (GetVersion 0x15), text. */
  static const unsigned char bad_cs[] = { 0x01, 0x03, 0x00, 0x27, 0xDA };
  static const unsigned char get_version[] = { 0x01, 0x03, 0x00, 0x15, 0xE9 };
  static const unsigned char text[] = "ID?\nBOOTLOADER\nMODES?\n";
  /* Inside a text line, and twice in a row. */
  static const unsigned char in_line[] = { 'I', 'D', 0x01, 0x03, 0x00, 0x27, 0xDB, '\n' };
  static const unsigned char twice[] = { 0x01, 0x03, 0x00, 0x27, 0xDB, 0x01, 0x03, 0x00, 0x27, 0xDB };

  CHECK("exact", exact, 1);
  CHECK("after NAK and a stray SOF", after_nak, 1);
  CHECK("restart after a broken frame", restart, 1);
  CHECK("wrong checksum", bad_cs, 0);
  CHECK("GetVersion", get_version, 0);
  CHECK("text commands", text, 0);
  CHECK("inside a text line", in_line, 1);
  CHECK("twice", twice, 2);

  /* Every 5-byte window of every other byte value: only the frame matches. */
  int stray = 0;
  for (int b = 0; b < 256; b++) {
    unsigned char run[64];
    memset(run, b, sizeof run);
    stray += count(run, sizeof run);
  }
  if (stray) {
    printf("FAIL repeated bytes: %d matches\n", stray);
    failures++;
  }

  /* Lone NAK (zwave-js start-up). Events: byte at a time; check at a time. */
  {
    zwave_nak_t n = { 0 };
    /* First byte since boot, then silence: triggers after 200 ms, once. */
    int start = zwave_nak_feed(&n, 0x15, 5000);
    int early = zwave_nak_due(&n, 5199);
    int due = zwave_nak_due(&n, 5200);
    int again = zwave_nak_due(&n, 9000);
    if (!start || early || !due || again) {
      printf("FAIL lone NAK at boot: start=%d early=%d due=%d again=%d\n", start, early, due, again);
      failures++;
    }
  }
  {
    zwave_nak_t n = { 0 };
    /* NAK right after other traffic (< 1 s): ignored. */
    zwave_nak_feed(&n, 'x', 1000);
    int start = zwave_nak_feed(&n, 0x15, 1999);
    if (start || zwave_nak_due(&n, 5000)) {
      printf("FAIL NAK without quiet before\n");
      failures++;
    }
    /* After 1 s of quiet: a candidate. */
    start = zwave_nak_feed(&n, 0x15, 2999);
    if (!start) {
      printf("FAIL NAK after 1 s of quiet not a candidate\n");
      failures++;
    }
    /* Followed by another byte within 200 ms (uart_flash --via zwave sends
     * NAK, then the 0x27 frame 100 ms later): cancelled. */
    zwave_nak_feed(&n, 0x01, 3099);
    if (zwave_nak_due(&n, 4000)) {
      printf("FAIL NAK followed by a byte still triggered\n");
      failures++;
    }
  }
  {
    zwave_nak_t n = { 0 };
    /* Inside a text stream and a binary probe (amb8465-style FF ... 15 ...). */
    static const unsigned char probe[] = { 0xFF, 0x0A, 0x15, 0x15, 0x00, 'I', 'D', '?', '\n' };
    int hits = 0;
    for (unsigned i = 0; i < sizeof probe; i++) {
      hits += zwave_nak_feed(&n, probe[i], 100 + i);
    }
    hits += zwave_nak_due(&n, 100000);
    if (hits) {
      printf("FAIL NAK inside other traffic: %d\n", hits);
      failures++;
    }
  }
  {
    zwave_nak_t n = { 0 };
    /* Clock wrap. */
    zwave_nak_feed(&n, 'x', 0xFFFFFF00u);
    int start = zwave_nak_feed(&n, 0x15, 0xFFFFFF00u + 1500u);
    int due = zwave_nak_due(&n, 0xFFFFFF00u + 1700u);
    if (!start || !due) {
      printf("FAIL clock wrap: start=%d due=%d\n", start, due);
      failures++;
    }
  }

  printf("%s (%d failures)\n", failures ? "FAILED" : "ok", failures);
  return failures != 0;
}
