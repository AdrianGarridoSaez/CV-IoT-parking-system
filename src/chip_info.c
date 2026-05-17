#include "chip_info.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include <stdio.h>

void chip_info_print(void)
{
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);

    printf("=== CHIP INFO ===\n");

    // Modelo
    printf("Model: ");
    switch (chip_info.model)
    {
    case CHIP_ESP32:
        printf("ESP32\n");
        break;
    case CHIP_ESP32S2:
        printf("ESP32-S2\n");
        break;
    case CHIP_ESP32S3:
        printf("ESP32-S3\n");
        break;
    case CHIP_ESP32C3:
        printf("ESP32-C3\n");
        break;
    case CHIP_ESP32C6:
        printf("ESP32-C6\n");
        break;
    case CHIP_ESP32H2:
        printf("ESP32-H2\n");
        break;
    default:
        printf("Unknown\n");
        break;
    }

    // Núcleos
    printf("Cores: %d\n", chip_info.cores);

    // Features
    printf("Features:");
    if (chip_info.features & CHIP_FEATURE_WIFI_BGN)
        printf(" WiFi");
    if (chip_info.features & CHIP_FEATURE_BLE)
        printf(" BLE");
    if (chip_info.features & CHIP_FEATURE_BT)
        printf(" BT");
    printf("\n");

    // Flash size
    uint32_t flash_size = 0;
    if (esp_flash_get_size(NULL, &flash_size) == ESP_OK)
    {
        printf("Flash size: %lu MB\n",
               (unsigned long)(flash_size / (1024 * 1024)));
    }
    else
    {
        printf("Flash size: unknown\n");
    }
    printf("=================\n\n");
}
