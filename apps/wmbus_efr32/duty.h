/*
 * EU duty-cycle limits for transmitting (CLAUDE.md hard rule; ETSI EN 300 220,
 * ERC/REC 70-03 annex 1 bands h1.4, h1.5, h1.6):
 *   868.0  - 868.6  MHz   1 %    36 s per hour
 *   868.7  - 869.2  MHz   0.1 %  3.6 s per hour
 *   869.4  - 869.65 MHz   10 %   360 s per hour
 * A transmission is allowed only if its whole occupied bandwidth lies inside
 * one band and the band's airtime over the last hour, this transmission
 * included, stays within the limit. Nothing outside these bands is allowed.
 *
 * The hour is kept as 60 one-minute buckets: a bucket counts in full for as
 * long as any of it is within the last 60 minutes, so the limiter errs on the
 * safe side (up to one minute too long). Pure C, tested on the host
 * (tests/test_duty.c).
 */
#ifndef DUTY_H
#define DUTY_H

#include <stdbool.h>
#include <stdint.h>

#define DUTY_BANDS 3

/* Clears all bookkeeping (at boot). */
void duty_init(void);

/* Band index that holds [freq - bw/2, freq + bw/2], or -1. */
int duty_band(uint32_t freq_hz, uint32_t bw_hz);

/* Airtime used in the band over the last hour, and its limit, in us. */
uint32_t duty_used_us(int band, uint64_t now_ms);
uint32_t duty_limit_us(int band);

/* True if a transmission of airtime_us may start now. */
bool duty_allow(uint32_t freq_hz, uint32_t bw_hz, uint32_t airtime_us, uint64_t now_ms);

/* Books a transmission that was allowed. */
void duty_record(uint32_t freq_hz, uint32_t bw_hz, uint32_t airtime_us, uint64_t now_ms);

#endif /* DUTY_H */
