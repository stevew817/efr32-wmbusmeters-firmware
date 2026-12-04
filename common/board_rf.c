#include "board_rf.h"

#include <stdio.h>

#include "board.h"
#include "em_cmu.h"
#include "em_gpio.h"

#if defined(BOARD_RF_PATH_PINS)
typedef struct {
  GPIO_Port_TypeDef port;
  uint8_t pin;
  uint8_t level;
} rf_pin_t;

static const rf_pin_t rf_pins[] = BOARD_RF_PATH_PINS;
#define RF_PIN_COUNT (sizeof rf_pins / sizeof rf_pins[0])
#endif

void board_rf_path_init(void)
{
#if defined(BOARD_RF_PATH_PINS)
  CMU_ClockEnable(cmuClock_GPIO, true);
  for (unsigned i = 0; i < RF_PIN_COUNT; i++) {
    /* Push-pull, driven to the level from the first instant (the DOUT
     * argument is applied before the mode). */
    GPIO_PinModeSet(rf_pins[i].port, rf_pins[i].pin, gpioModePushPull, rf_pins[i].level);
  }
#endif
}

void board_rf_path_print(void)
{
#if defined(BOARD_RF_PATH_PINS)
  printf("#rfpath %s", BOARD_RF_PATH_NAME);
  for (unsigned i = 0; i < RF_PIN_COUNT; i++) {
    printf(" P%c%u=%u", 'A' + (int)rf_pins[i].port, rf_pins[i].pin, rf_pins[i].level);
  }
  printf("\n");
#else
  printf("#rfpath fixed\n");
#endif
}
