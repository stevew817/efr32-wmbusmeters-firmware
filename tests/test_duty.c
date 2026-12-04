/* Host unit tests for apps/wmbus_efr32/duty.c. Run: make -C tests */
#include <stdio.h>

#include "duty.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

#define MIN_MS 60000ull
#define S_FREQ 868300000u   /* T2/S2 other-to-meter */
#define S_BW   166000u
#define C_FREQ 869525000u   /* C2 other-to-meter */
#define C_BW   100000u

static void test_bands(void)
{
  CHECK(duty_band(S_FREQ, S_BW) == 0);
  CHECK(duty_band(C_FREQ, C_BW) == 2);
  CHECK(duty_band(868950000u, 200000u) == 1);     /* 868.85-869.05 */
  CHECK(duty_band(868950000u, 600000u) == -1);    /* 868.65-869.25: over both edges */
  CHECK(duty_band(868550000u, 100000u) == 0);     /* exactly up to 868.6 */
  CHECK(duty_band(868550000u, 100002u) == -1);    /* 1 Hz over */
  CHECK(duty_band(868650000u, 0u) == -1);         /* gap between bands */
  CHECK(duty_band(869300000u, 0u) == -1);
  CHECK(duty_band(869700000u, 0u) == -1);
  CHECK(duty_band(433920000u, 0u) == -1);
  CHECK(duty_band(0u, 0u) == -1);
  CHECK(duty_band(1000u, 4000u) == -1);
}

static void test_one_percent(void)
{
  duty_init();
  uint64_t t = 1000 * MIN_MS; /* arbitrary start */
  /* 36 s per hour: 36 transmissions of 1 s fit, the 37th doesn't. */
  for (int i = 0; i < 36; i++) {
    CHECK(duty_allow(S_FREQ, S_BW, 1000000u, t + (uint64_t)i * 1000));
    duty_record(S_FREQ, S_BW, 1000000u, t + (uint64_t)i * 1000);
  }
  CHECK(duty_used_us(0, t + 40000) == 36000000u);
  CHECK(!duty_allow(S_FREQ, S_BW, 1u, t + 40000));
  /* Other bands are not affected. */
  CHECK(duty_allow(C_FREQ, C_BW, 1000000u, t + 40000));
  /* Still blocked 59 minutes later (the bucket is within the hour)... */
  CHECK(!duty_allow(S_FREQ, S_BW, 1u, t + 59 * MIN_MS));
  /* ...free again once its minute has left the last 60. */
  CHECK(duty_allow(S_FREQ, S_BW, 36000000u, t + 60 * MIN_MS));
  CHECK(duty_used_us(0, t + 60 * MIN_MS) == 0);
}

static void test_spread_over_the_hour(void)
{
  duty_init();
  uint64_t t = 5 * MIN_MS;
  /* 0.6 s every minute = 36 s per hour: always allowed, never more. */
  for (int m = 0; m < 180; m++) {
    uint64_t now = t + (uint64_t)m * MIN_MS;
    CHECK(duty_allow(S_FREQ, S_BW, 600000u, now));
    duty_record(S_FREQ, S_BW, 600000u, now);
    CHECK(duty_used_us(0, now) <= 36000000u);
  }
  /* A bucket reused after an hour starts from zero. */
  CHECK(duty_used_us(0, t + 180 * MIN_MS) == 59u * 600000u);
}

static void test_tenth_percent(void)
{
  duty_init();
  CHECK(duty_limit_us(1) == 3600000u);
  CHECK(duty_allow(868950000u, 200000u, 3600000u, 0));
  CHECK(!duty_allow(868950000u, 200000u, 3600001u, 0));
  duty_record(868950000u, 200000u, 3600000u, 0);
  CHECK(!duty_allow(868950000u, 200000u, 1u, MIN_MS));
}

static void test_outside_bands_never(void)
{
  duty_init();
  CHECK(!duty_allow(868650000u, 0u, 1u, 0));
  duty_record(868650000u, 0u, 1000u, 0); /* ignored */
  for (int b = 0; b < DUTY_BANDS; b++) {
    CHECK(duty_used_us(b, 0) == 0);
  }
  CHECK(duty_used_us(-1, 0) == 0 && duty_used_us(DUTY_BANDS, 0) == 0);
}

int main(void)
{
  test_bands();
  test_one_percent();
  test_spread_over_the_hour();
  test_tenth_percent();
  test_outside_bands_never();
  printf("%s (%d failures)\n", failures ? "FAILED" : "ok", failures);
  return failures != 0;
}
