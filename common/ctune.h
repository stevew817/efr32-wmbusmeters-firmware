/*
 * HFXO CTUNE: where the factory calibration is, and what is in use.
 *
 * The SDK's sl_device_init_hfxo() quietly falls back to
 * SL_DEVICE_INIT_HFXO_CTUNE when it finds no calibration. This module
 * reports instead, so the firmware can say so (hard rule: never fall back
 * silently to the default CTUNE).
 */
#ifndef CTUNE_H
#define CTUNE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
  int source;               /* BOARD_CTUNE_SRC_* from the board layer */
  bool has_devinfo_cal;     /* the part has DEVINFO->MODXOCAL */
  uint32_t moduleinfo;      /* DEVINFO->MODULEINFO (0 if absent) */
  uint32_t modxocal;        /* DEVINFO->MODXOCAL (0 if absent) */
  bool devinfo_valid;       /* MODULEINFO.HFXOCALVAL says MODXOCAL is valid */
  uint16_t devinfo_ctune;   /* MODXOCAL.HFXOCTUNE */
  uint16_t mfg_token;       /* raw 16-bit token at 0x0FE00100, 0xFFFF = blank */
  bool found;               /* the board's CTUNE source holds a value */
  uint16_t expected;        /* that value, if found */
  uint16_t applied;         /* CTUNE the HFXO runs with now (CMU) */
} ctune_info_t;

void ctune_read(ctune_info_t *info);

/* Prints the result as "#ctune ..." log lines. Returns info->found. */
bool ctune_print(const ctune_info_t *info);

#endif /* CTUNE_H */
