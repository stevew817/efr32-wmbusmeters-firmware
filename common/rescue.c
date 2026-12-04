#include "rescue.h"

#include <stdbool.h>
#include <stdio.h>

#include "board.h"
#include "btl_interface.h"
#include "em_cmu.h"
#include "em_device.h"
#include "em_gpio.h"
#include "em_rmu.h"
#include "em_wdog.h"
#include "sl_sleeptimer.h"

#if defined(_SILICON_LABS_32B_SERIES_2)
/* Series 2 keeps the reset cause in the EMU. */
#define RMU_RSTCAUSE_PORST      EMU_RSTCAUSE_POR
#define RMU_RSTCAUSE_EXTRST     EMU_RSTCAUSE_PIN
#define RMU_RSTCAUSE_LOCKUPRST  EMU_RSTCAUSE_LOCKUP
#define RMU_RSTCAUSE_SYSREQRST  EMU_RSTCAUSE_SYSREQ
#define RMU_RSTCAUSE_WDOGRST    EMU_RSTCAUSE_WDOG0
#define RMU_RSTCAUSE_EM4RST     EMU_RSTCAUSE_EM4
#endif

#define SETTLE_US 2000u /* pulls charging an undriven line */

static uint32_t reset_cause;
static bool hatch_at_boot; /* held at boot, but no UART bootloader to go to */

#if defined(BOARD_RESCUE_PINS)
typedef struct {
  GPIO_Port_TypeDef port;
  uint8_t pin;
  uint8_t level; /* trigger level */
} rescue_pin_t;

static const rescue_pin_t rescue_pins[] = BOARD_RESCUE_PINS;
#define RESCUE_PIN_COUNT (sizeof rescue_pins / sizeof rescue_pins[0])

static void pins_enable(void)
{
  for (unsigned i = 0; i < RESCUE_PIN_COUNT; i++) {
    /* Input with a pull away from the trigger level: DOUT selects the
     * pull direction (1 = up). */
    GPIO_PinModeSet(rescue_pins[i].port, rescue_pins[i].pin, gpioModeInputPull,
                    rescue_pins[i].level ? 0 : 1);
  }
}

static bool pattern_set(void)
{
  for (unsigned i = 0; i < RESCUE_PIN_COUNT; i++) {
    if (GPIO_PinInGet(rescue_pins[i].port, rescue_pins[i].pin) != rescue_pins[i].level) {
      return false;
    }
  }
  return true;
}
#else
static void pins_enable(void) {}
static bool pattern_set(void) { return false; }
#endif

/* Busy-wait on the core's cycle counter, which needs no set-up beyond
 * TRCENA. With `while_set`, stop early (returning false) as soon as the
 * pattern goes away. */
static bool wait_us(uint32_t us, bool while_set)
{
  uint32_t per_us = (SystemCoreClock + 999999u) / 1000000u; /* round up: never shorter */
  uint32_t start = DWT->CYCCNT;
  while (DWT->CYCCNT - start < us * per_us) {
    if (while_set && !pattern_set()) {
      return false;
    }
  }
  return true;
}

static void wdog_stop(void)
{
  WDOGn_SyncWait(DEFAULT_WDOG);
  WDOGn_Enable(DEFAULT_WDOG, false);
}

void rescue_reboot_to_bootloader(void)
{
  wdog_stop();
  bootloader_rebootAndInstall();
}

static bool uart_bootloader(void)
{
  BootloaderInformation_t info;
  bootloader_getInfo(&info);
  return info.type == SL_BOOTLOADER && (info.capabilities & BOOTLOADER_CAPABILITY_COMMUNICATION) != 0;
}

void rescue_early(void)
{
  reset_cause = RMU_ResetCauseGet();
  RMU_ResetCauseClear();

  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  CMU_ClockEnable(cmuClock_GPIO, true);
#if defined(_SILICON_LABS_32B_SERIES_1)
  /* Series 1 watchdog registers sit behind the low-energy interface. */
  CMU_ClockEnable(cmuClock_HFLE, true);
#else
  CMU_ClockEnable(cmuClock_WDOG0, true);
#endif

  /* Whatever ran before (a reset doesn't always stop it) mustn't fire while
   * we decide. */
  wdog_stop();

  pins_enable();
  wait_us(SETTLE_US, false);
  /* Normal boot: the pattern isn't there, so this returns at once.
   * Otherwise it has to hold for the whole time, so a glitch can't trigger
   * it. Without a bootloader that takes images over the UART (the BRD4202A
   * kit's is OTA-only) the reboot would only come back here: skip it. */
  if (pattern_set() && wait_us(RESCUE_HOLD_MS * 1000u, true)) {
    if (uart_bootloader()) {
      bootloader_rebootAndInstall(); /* watchdog is stopped */
    }
    hatch_at_boot = true; /* reported by rescue_print() */
  }

  /* A watchdog timeout resets the whole chip, the watchdog included. */
#if defined(_RMU_CTRL_WDOGRMODE_MASK)
  RMU_ResetControl(rmuResetWdog, rmuResetModeFull);
#endif
  WDOG_Init_TypeDef init = WDOG_INIT_DEFAULT;
  init.enable = true;
  init.debugRun = false; /* a debugger halt mustn't reset the chip */
  init.em2Run = true;
  init.em3Run = true;
  init.lock = false;     /* rescue_reboot_to_bootloader() has to stop it */
#if defined(_SILICON_LABS_32B_SERIES_1)
  init.clkSel = wdogClkSelULFRCO;
#else
  /* The SDK's sl_device_init_clocks() would move the running watchdog to a
   * 32 kHz clock (a 125 ms timeout); the build removes that line
   * (scripts/build-in-container.sh). */
  CMU_ClockSelectSet(cmuClock_WDOG0, cmuSelect_ULFRCO);
#endif
  init.perSel = wdogPeriod_4k;
  WDOGn_Init(DEFAULT_WDOG, &init);
}

static sl_sleeptimer_timer_handle_t wake_timer;

static void wake_cb(sl_sleeptimer_timer_handle_t *t, void *data)
{
  (void)t;
  (void)data;
  /* Nothing: the interrupt alone makes sl_power_manager_sleep() return, so
   * the main loop runs rescue_poll(). The feed must stay in the loop. */
}

void rescue_init(void)
{
  sl_sleeptimer_start_periodic_timer_ms(&wake_timer, RESCUE_WDOG_MS / 4u, wake_cb, NULL, 0, 0);
}

void rescue_poll(void)
{
  WDOGn_Feed(DEFAULT_WDOG);

  /* The hatch at run time: seen at two passes at least RESCUE_HOLD_MS
   * apart, and at every pass in between. */
  static bool seen, reported;
  static uint32_t since;
  if (!pattern_set()) {
    seen = false;
    reported = false;
    return;
  }
  uint32_t now = sl_sleeptimer_get_tick_count();
  if (!seen) {
    seen = true;
    since = now;
  } else if (sl_sleeptimer_tick_to_ms(now - since) >= RESCUE_HOLD_MS) {
    if (uart_bootloader()) {
      printf("#rescue: hatch set, rebooting into the bootloader\n");
      fflush(stdout);
      sl_sleeptimer_delay_millisecond(20); /* let the USART drain */
      rescue_reboot_to_bootloader();
    } else if (!reported) {
      /* Rebooting would only come back here (OTA-only bootloader). */
      printf("#rescue: hatch set, but no UART bootloader: not rebooting\n");
      reported = true;
    }
  }
}

void rescue_print(void)
{
  static const struct {
    uint32_t bit;
    const char *name;
  } causes[] = {
    { RMU_RSTCAUSE_PORST, "por" },
    { RMU_RSTCAUSE_EXTRST, "pin" },
    { RMU_RSTCAUSE_LOCKUPRST, "lockup" },
    { RMU_RSTCAUSE_SYSREQRST, "sysreq" },
    { RMU_RSTCAUSE_WDOGRST, "wdog" },
    { RMU_RSTCAUSE_EM4RST, "em4" },
  };
  printf("#reset cause=0x%08lx (", (unsigned long)reset_cause);
  const char *sep = "";
  for (unsigned i = 0; i < sizeof causes / sizeof causes[0]; i++) {
    if (reset_cause & causes[i].bit) {
      printf("%s%s", sep, causes[i].name);
      sep = ",";
    }
  }
  printf("%s)\n", *sep ? "" : "other");
#if defined(BOARD_RESCUE_PINS)
  printf("#rescue hatch=\"%s\"", BOARD_RESCUE_NAME);
  for (unsigned i = 0; i < RESCUE_PIN_COUNT; i++) {
    printf(" P%c%u=%u", 'A' + (int)rescue_pins[i].port, rescue_pins[i].pin, rescue_pins[i].level);
  }
  printf(" wdog_ms=%u now", RESCUE_WDOG_MS);
  for (unsigned i = 0; i < RESCUE_PIN_COUNT; i++) {
    printf(" P%c%u=%u", 'A' + (int)rescue_pins[i].port, rescue_pins[i].pin,
           (unsigned)GPIO_PinInGet(rescue_pins[i].port, rescue_pins[i].pin));
  }
  printf("\n");
  if (hatch_at_boot) {
    printf("#rescue: hatch held at boot, but no UART bootloader: not rebooting\n");
  }
#else
  printf("#rescue hatch=none wdog_ms=%u\n", RESCUE_WDOG_MS);
#endif
}

void rescue_hang(void)
{
  printf("OK\n");
  fflush(stdout);
  for (;;) {
    /* interrupts stay on; only the main loop feeds the watchdog */
  }
}
