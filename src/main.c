#include <stdio.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "chip_info.h"
#include "wifi.h"
#include "mqtt_config.h"
#include "user_config.h"
#include "producer.h"
#include "consumer.h"
#include "gateway.h"
#include "nvs_config.h"
#include "espnow_config.h"
#include "esp_wifi.h"

typedef enum
{
    ROLE_PRODUCTOR,
    ROLE_CONSUMIDOR,
    ROLE_GATEWAY,
    ROLE_DESCONOCIDO
} device_role_t;

#ifdef IS_PRODUCTOR
static const device_role_t role = ROLE_PRODUCTOR;
#elif defined(IS_CONSUMER)
static const device_role_t role = ROLE_CONSUMIDOR;
#elif defined(IS_GATEWAY)
static const device_role_t role = ROLE_GATEWAY;
#else
static const device_role_t role = ROLE_DESCONOCIDO;
#endif

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(5000));
    printf("====================================\n");
    printf("Iniciando aplicación IoT...\n");
    printf("====================================\n");

    chip_info_print();

    // Inicializar NVS (necesario para WiFi)
    ESP_ERROR_CHECK(nvs_config_init());

    // Inicializar WiFi
    printf("Inicializando WiFi...\n");
    wifi_init();
    wait_for_wifi_connection();
    printf("✓ WiFi conectado\n\n");

    // Ejecutar según el rol
    if (role == ROLE_PRODUCTOR)
    {
        printf("🚀 Iniciando modo PRODUCTOR (ESP-NOW)\n");
        printf("════════════════════════════════════\n");

        // Obtener y mostrar MAC del productor
        uint8_t mac[6];
        ESP_ERROR_CHECK(esp_wifi_get_mac(WIFI_IF_STA, mac));
        printf("MAC STA de este dispositivo (PRODUCTOR):\n");
        printf("   " MAC_FMT "\n\n", MAC_ARGS(mac));

        // MAC del consumidor (configurada en include/user_config.h)
        uint8_t consumer_mac[6] = CONSUMER_MAC_ADDR;
        printf("MAC del CONSUMIDOR (desde user_config.h):\n");
        printf("   " MAC_FMT "\n\n", MAC_ARGS(consumer_mac));

        printf("Inicializando ESP-NOW como productor...\n");

        esp_err_t ret = espnow_init_producer(consumer_mac);
        if (ret != ESP_OK)
        {
            printf("✗ Error inicializando ESP-NOW\n");
            return;
        }
        printf("✓ ESP-NOW inicializado como productor\n");

        // Esperar a que ESP-NOW esté completamente listo
        printf("Esperando sincronización ESP-NOW...\n");
        vTaskDelay(pdMS_TO_TICKS(2000));
        printf("✓ ESP-NOW listo\n\n");

        // Iniciar tarea del productor
        producer_task();
    }
    else if (role == ROLE_CONSUMIDOR)
    {
        printf("📡 Iniciando modo CONSUMIDOR (ESP-NOW + MQTT)\n");
        printf("════════════════════════════════════\n");

        // Obtener y mostrar MAC del consumidor
        uint8_t mac[6];
        ESP_ERROR_CHECK(esp_wifi_get_mac(WIFI_IF_STA, mac));
        printf("👉 MAC STA de este dispositivo (CONSUMIDOR):\n");
        printf("   " MAC_FMT "\n", MAC_ARGS(mac));
        printf("   ⚠️  Copia esta MAC a CONSUMER_MAC_ADDR en include/user_config.h\n\n");

        // Inicializar ESP-NOW como consumidor
        printf("Inicializando ESP-NOW como consumidor...\n");

        // Forward declaration del callback (definido en consumer_espnow.c)
        extern void espnow_data_received(const uint8_t *mac_addr, const espnow_data_t *data);

        esp_err_t ret = espnow_init_consumer(espnow_data_received);
        if (ret != ESP_OK)
        {
            printf("✗ Error inicializando ESP-NOW\n");
            return;
        }
        printf("✓ ESP-NOW inicializado como consumidor\n");

        // Esperar a que ESP-NOW esté completamente listo
        printf("Esperando sincronización ESP-NOW...\n");
        vTaskDelay(pdMS_TO_TICKS(2000));
        printf("✓ ESP-NOW listo\n\n");

        // Iniciar tarea del consumidor (incluye MQTT)
        consumer_task();
    }
    else if (role == ROLE_GATEWAY)
    {
        printf("🚪 Iniciando modo GATEWAY (MQTT → LED pulse)\n");
        printf("════════════════════════════════════\n");

        // The gateway role is purely a MQTT subscriber + LED pulser — no
        // ESP-NOW is needed. WiFi is already up; just hand off to the task.
        gateway_task();
    }
    else // Esto no debería pasar, pero por si acaso
    {
        printf("❌ Rol del dispositivo no definido.\n");
        printf("Compila con 'pio run -e esp32_productor', '-e esp32_consumidor' o '-e esp32_gateway'\n");
        return;
    }
}