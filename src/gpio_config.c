#include "gpio_config.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_err.h"

void set_gpio_config(void)
{
    // Configure HCSR04 pins
    gpio_config_t trig_config = {
        .pin_bit_mask = (1ULL << TRIG1_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE};

    gpio_config_t echo_config = {
        .pin_bit_mask = (1ULL << ECHO1_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE};

    ESP_ERROR_CHECK(gpio_config(&trig_config));
    ESP_ERROR_CHECK(gpio_config(&echo_config));
}

void set_gpio_config_dual_sensors(void)
{
    // Configure TRIG pins (outputs)
    gpio_config_t trig_config = {
        .pin_bit_mask = (1ULL << TRIG1_PIN) | (1ULL << TRIG2_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE};

    // Configure ECHO pins (inputs)
    gpio_config_t echo_config = {
        .pin_bit_mask = (1ULL << ECHO1_PIN) | (1ULL << ECHO2_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE};

    ESP_ERROR_CHECK(gpio_config(&trig_config));
    ESP_ERROR_CHECK(gpio_config(&echo_config));
}

void set_gpio_config_leds(void)
{
    gpio_config_t led_config = {
        .pin_bit_mask = (1ULL << LED_S1_OCCUPIED_PIN) |
                        (1ULL << LED_S1_FREE_PIN) |
                        (1ULL << LED_S2_OCCUPIED_PIN) |
                        (1ULL << LED_S2_FREE_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE};

    ESP_ERROR_CHECK(gpio_config(&led_config));

    gpio_set_level(LED_S1_OCCUPIED_PIN, 0);
    gpio_set_level(LED_S1_FREE_PIN, 0);
    gpio_set_level(LED_S2_OCCUPIED_PIN, 0);
    gpio_set_level(LED_S2_FREE_PIN, 0);
}

void leds_set_for_sensor(int sensor_idx, bool below_threshold)
{
    int occupied_pin = (sensor_idx == 1) ? LED_S1_OCCUPIED_PIN : LED_S2_OCCUPIED_PIN;
    int free_pin     = (sensor_idx == 1) ? LED_S1_FREE_PIN     : LED_S2_FREE_PIN;

    gpio_set_level(occupied_pin, below_threshold ? 1 : 0);
    gpio_set_level(free_pin,     below_threshold ? 0 : 1);
}