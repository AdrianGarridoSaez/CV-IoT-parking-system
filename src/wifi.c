#include "wifi.h"
#include "mqtt.h"

static EventGroupHandle_t wifi_event_group;
static const char *TAG2 = "WIFI";

void wifi_event_handler(void *arg, esp_event_base_t event_base,
                        int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START)
    {
        esp_wifi_connect();
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED)
    {
        ESP_LOGI(TAG2, "Reconectando WiFi con SSID = %s...", WIFI_SSID);
        esp_wifi_connect();
    }
    else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP)
    {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;

        ESP_LOGI(TAG2, "WiFi conectado");
        ESP_LOGI(TAG2, "IP obtenida: " IPSTR, IP2STR(&event->ip_info.ip));

        xEventGroupSetBits(wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

void wifi_init(void)
{

    wifi_event_group = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT,
        ESP_EVENT_ANY_ID,
        &wifi_event_handler,
        NULL,
        NULL));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT,
        IP_EVENT_STA_GOT_IP,
        &wifi_event_handler,
        NULL,
        NULL));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASS,
        },
    };

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(ESP_IF_WIFI_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    // ── Critical for ESP-NOW reception ──────────────────────────────────────
    // The default ESP-IDF WiFi config enables WIFI_PS_MIN_MODEM power-save,
    // which puts the radio to sleep between AP beacons. AP-buffered frames
    // wake it up; peer-to-peer ESP-NOW frames don't. The result: a quiet
    // consumer-style board may MAC-ACK frames at hardware level (because the
    // radio briefly wakes) but never deliver them to the ESP-NOW driver.
    //
    // Disabling power save keeps the radio always-on. Higher current draw,
    // but mandatory for reliable ESP-NOW peer-to-peer comms.
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
}

void wait_for_wifi_connection()
{
    ESP_LOGI(TAG2, "Esperando conexión WiFi...");

    xEventGroupWaitBits(
        wifi_event_group,
        WIFI_CONNECTED_BIT,
        pdFALSE,
        pdTRUE,
        portMAX_DELAY);

    ESP_LOGI(TAG2, "WiFi listo para comunicaciones (SSID = %s)", WIFI_SSID);
}
