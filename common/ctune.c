#include "ctune.h"

#include <stdio.h>

#include "board.h"
#include "em_device.h"

#define MFG_CTUNE_ADDR 0x0FE00100UL

void ctune_read(ctune_info_t *info)
{
  *info = (ctune_info_t){ 0 };
  info->source = BOARD_CTUNE_SOURCE;

#if defined(_DEVINFO_MODXOCAL_HFXOCTUNE_MASK)
  info->has_devinfo_cal = true;
  info->moduleinfo = DEVINFO->MODULEINFO;
  info->modxocal = DEVINFO->MODXOCAL;
  /* HFXOCALVAL is 0 when the value is valid (same test as the SDK). */
  info->devinfo_valid = (info->moduleinfo & _DEVINFO_MODULEINFO_HFXOCALVAL_MASK) == 0;
  info->devinfo_ctune = (uint16_t)(info->modxocal & _DEVINFO_MODXOCAL_HFXOCTUNE_MASK);
#elif defined(_DEVINFO_MODXOCAL_HFXOCTUNEXIANA_MASK)
  /* Series 2: XI and XO are trimmed separately. The SDK takes the XI value
   * and derives XO from it, so XI is the one to compare. */
  info->has_devinfo_cal = true;
  info->moduleinfo = DEVINFO->MODULEINFO;
  info->modxocal = DEVINFO->MODXOCAL;
  info->devinfo_valid = (info->moduleinfo & _DEVINFO_MODULEINFO_HFXOCALVAL_MASK) == 0;
  info->devinfo_ctune = (uint16_t)(info->modxocal & _DEVINFO_MODXOCAL_HFXOCTUNEXIANA_MASK);
#endif

  info->mfg_token = *(const volatile uint16_t *)MFG_CTUNE_ADDR;

  switch (info->source) {
    case BOARD_CTUNE_SRC_DEVINFO:
      info->found = info->has_devinfo_cal && info->devinfo_valid;
      info->expected = info->devinfo_ctune;
      break;
    case BOARD_CTUNE_SRC_MFG_TOKEN:
      info->found = info->mfg_token != 0xFFFF;
      info->expected = info->mfg_token;
      break;
    default:
      info->found = false;
      break;
  }

#if defined(_HFXO_XTALCTRL_CTUNEXIANA_MASK)
  info->applied = (uint16_t)((HFXO0->XTALCTRL & _HFXO_XTALCTRL_CTUNEXIANA_MASK)
                             >> _HFXO_XTALCTRL_CTUNEXIANA_SHIFT);
#else
  info->applied = (uint16_t)((CMU->HFXOSTEADYSTATECTRL & _CMU_HFXOSTEADYSTATECTRL_CTUNE_MASK)
                             >> _CMU_HFXOSTEADYSTATECTRL_CTUNE_SHIFT);
#endif
}

static const char *source_name(int source)
{
  switch (source) {
    case BOARD_CTUNE_SRC_DEVINFO:   return "devinfo";
    case BOARD_CTUNE_SRC_MFG_TOKEN: return "mfg_token";
    default:                        return "unknown";
  }
}

bool ctune_print(const ctune_info_t *info)
{
  if (info->has_devinfo_cal) {
    printf("#ctune devinfo moduleinfo=0x%08lx modxocal=0x%08lx hfxocalval=%s hfxoctune=%u\n",
           (unsigned long)info->moduleinfo, (unsigned long)info->modxocal,
           info->devinfo_valid ? "valid" : "notvalid", info->devinfo_ctune);
  } else {
    printf("#ctune devinfo absent (part has no MODXOCAL)\n");
  }
  if (info->mfg_token == 0xFFFF) {
    printf("#ctune mfg_token blank (0x0FE00100 = 0xffff)\n");
  } else {
    printf("#ctune mfg_token=%u (0x%04x)\n", info->mfg_token, info->mfg_token);
  }
  if (info->found) {
    printf("#ctune source=%s value=%u applied=%u%s\n", source_name(info->source),
           info->expected, info->applied,
           info->applied == info->expected ? "" : " MISMATCH");
  } else {
    printf("#ctune source=%s MISSING applied=%u (SDK default, frequency error likely)\n",
           source_name(info->source), info->applied);
  }
  return info->found;
}
