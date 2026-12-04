#include "duty.h"

#include <string.h>

#define MINUTES 60u

static const struct {
  uint32_t lo_hz;
  uint32_t hi_hz;
  uint32_t limit_us; /* per hour */
} bands[DUTY_BANDS] = {
  { 868000000u, 868600000u, 36000000u },  /* 1 %   */
  { 868700000u, 869200000u, 3600000u },   /* 0.1 % */
  { 869400000u, 869650000u, 360000000u }, /* 10 %  */
};

static struct {
  uint32_t minute[MINUTES]; /* absolute minute (now_ms / 60000) of the bucket */
  uint32_t used_us[MINUTES];
} book[DUTY_BANDS];

void duty_init(void)
{
  memset(book, 0, sizeof book);
}

int duty_band(uint32_t freq_hz, uint32_t bw_hz)
{
  uint32_t half = bw_hz / 2u + (bw_hz & 1u);
  if (freq_hz < half) {
    return -1;
  }
  for (int b = 0; b < DUTY_BANDS; b++) {
    if (freq_hz - half >= bands[b].lo_hz && freq_hz + half <= bands[b].hi_hz) {
      return b;
    }
  }
  return -1;
}

uint32_t duty_limit_us(int band)
{
  return band >= 0 && band < DUTY_BANDS ? bands[band].limit_us : 0;
}

uint32_t duty_used_us(int band, uint64_t now_ms)
{
  if (band < 0 || band >= DUTY_BANDS) {
    return 0;
  }
  uint32_t now_min = (uint32_t)(now_ms / 60000u);
  uint64_t sum = 0;
  for (unsigned i = 0; i < MINUTES; i++) {
    /* Buckets of minutes now_min-59 .. now_min. */
    if (book[band].used_us[i] && now_min - book[band].minute[i] < MINUTES) {
      sum += book[band].used_us[i];
    }
  }
  return sum > UINT32_MAX ? UINT32_MAX : (uint32_t)sum;
}

bool duty_allow(uint32_t freq_hz, uint32_t bw_hz, uint32_t airtime_us, uint64_t now_ms)
{
  int b = duty_band(freq_hz, bw_hz);
  if (b < 0) {
    return false;
  }
  uint64_t total = (uint64_t)duty_used_us(b, now_ms) + airtime_us;
  return total <= bands[b].limit_us;
}

void duty_record(uint32_t freq_hz, uint32_t bw_hz, uint32_t airtime_us, uint64_t now_ms)
{
  int b = duty_band(freq_hz, bw_hz);
  if (b < 0) {
    return;
  }
  uint32_t now_min = (uint32_t)(now_ms / 60000u);
  unsigned i = now_min % MINUTES;
  if (book[b].minute[i] != now_min) {
    book[b].minute[i] = now_min;
    book[b].used_us[i] = 0;
  }
  uint64_t u = (uint64_t)book[b].used_us[i] + airtime_us;
  book[b].used_us[i] = u > UINT32_MAX ? UINT32_MAX : (uint32_t)u;
}
