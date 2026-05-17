#include "nvs_config.h"
#include "nvs_flash.h"
#include "esp_log.h"

static const char *TAG = "NVS_CONFIG";

esp_err_t nvs_config_init(void)
{
    ESP_LOGI(TAG, "Inicializando NVS...");

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_LOGW(TAG, "NVS necesita ser borrado y reinicializado");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }

    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "✓ NVS inicializado correctamente");
    }
    else
    {
        ESP_LOGE(TAG, "❌ Error inicializando NVS: %s", esp_err_to_name(ret));
    }

    return ret;
}