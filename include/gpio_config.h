#ifndef GPIO_CONFIG_H
#define GPIO_CONFIG_H

#include <stdbool.h>
#include "driver/gpio.h"
#include "driver/ledc.h"

void set_gpio_config(void);
void set_gpio_config_dual_sensors(void);
void set_gpio_config_leds(void);
void leds_set_for_sensor(int sensor_idx, bool below_threshold);

/* ================ GPIO pins ================ */

/* ------- HC-SR04 pins ------- */
#define TRIG1_PIN GPIO_NUM_19
#define ECHO1_PIN GPIO_NUM_21

#define TRIG2_PIN GPIO_NUM_22
#define ECHO2_PIN GPIO_NUM_23

/* ------- Mist-computing LEDs (producer side) -------
 * Two LEDs per sensor: OCCUPIED lights up when the sensor reads below
 * PARKING_THRESHOLD_CM, FREE lights up otherwise. Exactly one of the two
 * is lit at any given time.
 */
#define LED_S1_OCCUPIED_PIN GPIO_NUM_25
#define LED_S1_FREE_PIN     GPIO_NUM_26
#define LED_S2_OCCUPIED_PIN GPIO_NUM_27
#define LED_S2_FREE_PIN     GPIO_NUM_33

/* ------- Parking-gateway LEDs (gateway board) -------
 * Two LEDs simulate the entrance and exit barriers. Each pulses HIGH for
 * `duration_ms` whenever a car enters / leaves. Active-high — wire each as
 * GPIO → 220 Ω → LED anode → LED cathode → GND.
 *
 * We DO NOT use GPIO 2 here because it's a strapping pin AND the on-board
 * LED on most ESP32-DevKit boards — both cause "LED always on" symptoms
 * during boot and confusing active-low behaviour.
 */
#define GATEWAY_ENTRY_LED_PIN GPIO_NUM_25
#define GATEWAY_EXIT_LED_PIN  GPIO_NUM_26

/* ================ GPIO pins ================ */

#endif // GPIO_CONFIG_H
