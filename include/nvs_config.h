#ifndef NVS_CONFIG_H
#define NVS_CONFIG_H

#include "esp_err.h"

/**
 * @brief Initialize NVS (Non-Volatile Storage)
 *
 * This function initializes the NVS flash. If the flash needs to be erased
 * (due to no free pages or new version), it handles the erase and re-initialization
 * automatically.
 *
 * @return ESP_OK on success, or appropriate error code on failure
 */
esp_err_t nvs_config_init(void);

#endif // NVS_CONFIG_H