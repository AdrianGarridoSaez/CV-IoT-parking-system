#include "gateway.h"
#include "mqtt_config.h"
#include "user_config.h"
#include "gpio_config.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "mqtt_client.h"
#include "driver/gpio.h"
#include "cJSON.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "GATEWAY";

#define MQTT_TOPIC_GATEWAY  "gateway/open"
#define PULSE_QUEUE_LEN     8

typedef struct {
    uint32_t duration_ms;
    char     action[16];   // "entry" or "exit"
    char     plate[32];
    char     space_id[8];
} pulse_request_t;

static esp_mqtt_client_handle_t mqtt_client = NULL;
static QueueHandle_t            pulse_queue = NULL;

/* Pick the LED to pulse based on `action`. Unknown actions pulse the entry
 * LED by default. */
static int led_for_action(const char *action)
{
    if (action && strcmp(action, "exit") == 0) return GATEWAY_EXIT_LED_PIN;
    return GATEWAY_ENTRY_LED_PIN;
}

/* ── Pulse worker — runs the GPIO pulse outside of the MQTT event task ─── */
static void gateway_pulse_task(void *arg)
{
    (void)arg;
    pulse_request_t req;
    while (1) {
        if (xQueueReceive(pulse_queue, &req, portMAX_DELAY) != pdTRUE) continue;

        int led = led_for_action(req.action);
        const char *barrier = (led == GATEWAY_EXIT_LED_PIN) ? "EXIT" : "ENTRY";

        printf("\n🚪 GATE OPEN (%s) — %s | plate=%-9s | spot=%s | %lu ms\n",
               barrier,
               req.action[0] ? req.action : "?",
               req.plate[0]  ? req.plate  : "(no plate)",
               req.space_id[0] ? req.space_id : "?",
               (unsigned long)req.duration_ms);

        gpio_set_level(led, 1);
        vTaskDelay(pdMS_TO_TICKS(req.duration_ms));
        gpio_set_level(led, 0);

        printf("🚪 GATE CLOSED (%s)\n\n", barrier);
    }
}

/* ── JSON parsing — pushes a pulse request onto the queue ───────────────── */
static void parse_and_enqueue(const char *json, int len)
{
    pulse_request_t req = { .duration_ms = GATE_OPEN_DURATION_MS };

    cJSON *root = cJSON_ParseWithLength(json, len);
    if (root) {
        cJSON *dur = cJSON_GetObjectItem(root, "duration_ms");
        if (cJSON_IsNumber(dur) && dur->valueint > 0)
            req.duration_ms = (uint32_t)dur->valueint;

        cJSON *action = cJSON_GetObjectItem(root, "action");
        if (cJSON_IsString(action))
            strncpy(req.action, action->valuestring, sizeof(req.action) - 1);

        cJSON *plate = cJSON_GetObjectItem(root, "plate");
        if (cJSON_IsString(plate))
            strncpy(req.plate, plate->valuestring, sizeof(req.plate) - 1);

        cJSON *space = cJSON_GetObjectItem(root, "space_id");
        if (cJSON_IsString(space))
            strncpy(req.space_id, space->valuestring, sizeof(req.space_id) - 1);

        cJSON_Delete(root);
    } else {
        ESP_LOGW(TAG, "Could not parse JSON payload — using defaults");
    }

    if (xQueueSend(pulse_queue, &req, 0) != pdTRUE)
        ESP_LOGW(TAG, "Pulse queue full — request dropped");
}

/* ── MQTT event handler ──────────────────────────────────────────────────── */
static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)base;

    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
        esp_mqtt_client_subscribe(mqtt_client, MQTT_TOPIC_GATEWAY, 1);
        printf("✓ MQTT conectado — suscrito a %s\n", MQTT_TOPIC_GATEWAY);
        // Announce our presence (retained, QoS 1). LWT below covers crashes.
        esp_mqtt_client_publish(mqtt_client, "status/gateway",
                                "{\"online\":true}", 0, 1, 1);
        break;

    case MQTT_EVENT_DISCONNECTED:
        printf("⚠️  MQTT desconectado (el cliente reintentará)\n");
        break;

    case MQTT_EVENT_DATA: {
        esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;
        // Debug: log every incoming message so we can tell if the broker is
        // even delivering to us, regardless of topic matching.
        printf("📨 [GATEWAY] MQTT DATA on '%.*s' (%d bytes)\n",
               event->topic_len, event->topic, event->data_len);
        if ((int)strlen(MQTT_TOPIC_GATEWAY) == event->topic_len &&
            strncmp(event->topic, MQTT_TOPIC_GATEWAY, event->topic_len) == 0)
        {
            parse_and_enqueue(event->data, event->data_len);
        } else {
            printf("   (topic mismatch: expected '%s' len=%zu)\n",
                   MQTT_TOPIC_GATEWAY, strlen(MQTT_TOPIC_GATEWAY));
        }
        break;
    }

    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "MQTT error");
        break;

    default:
        break;
    }
}

/* ── Public entry point ──────────────────────────────────────────────────── */
void gateway_task(void)
{
    esp_log_level_set("mqtt_client",     ESP_LOG_NONE);
    esp_log_level_set("TRANSPORT_BASE",  ESP_LOG_NONE);
    esp_log_level_set("esp-tls",         ESP_LOG_NONE);
    esp_log_level_set("TRANSPORT",       ESP_LOG_NONE);

    printf("\n═══════════════════════════════════════════════════════\n");
    printf("  PARKING GATEWAY (LED simulator)\n");
    printf("  ENTRY LED : GPIO %d\n", GATEWAY_ENTRY_LED_PIN);
    printf("  EXIT  LED : GPIO %d\n", GATEWAY_EXIT_LED_PIN);
    printf("  Broker    : %s\n", BROKER_URI);
    printf("  Topic     : %s\n", MQTT_TOPIC_GATEWAY);
    printf("  Default pulse: %d ms\n", GATE_OPEN_DURATION_MS);
    printf("═══════════════════════════════════════════════════════\n\n");

    // ── GPIO setup — both LEDs as outputs, initially LOW (OFF)
    gpio_config_t led_cfg = {
        .pin_bit_mask = (1ULL << GATEWAY_ENTRY_LED_PIN) |
                        (1ULL << GATEWAY_EXIT_LED_PIN),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&led_cfg));
    gpio_set_level(GATEWAY_ENTRY_LED_PIN, 0);
    gpio_set_level(GATEWAY_EXIT_LED_PIN,  0);

    // ── Pulse queue + worker task
    pulse_queue = xQueueCreate(PULSE_QUEUE_LEN, sizeof(pulse_request_t));
    if (pulse_queue == NULL) {
        printf("✗ Could not create pulse queue\n");
        return;
    }
    xTaskCreate(gateway_pulse_task, "gateway_pulse", 4096, NULL, 5, NULL);

    // ── MQTT client (anonymous; Mosquitto allow_anonymous true)
    esp_mqtt_client_config_t cfg = {
        .broker.address.uri          = BROKER_URI,
        .credentials.client_id       = "esp32-gateway",
        .session.keepalive           = 120,
        .session.last_will.topic     = "status/gateway",
        .session.last_will.msg       = "{\"online\":false}",
        .session.last_will.msg_len   = sizeof("{\"online\":false}") - 1,
        .session.last_will.qos       = 1,
        .session.last_will.retain    = 1,
        .network.timeout_ms          = 10000,
        .network.reconnect_timeout_ms = 5000,
    };
    mqtt_client = esp_mqtt_client_init(&cfg);
    if (mqtt_client == NULL) {
        printf("✗ Could not init MQTT client\n");
        return;
    }
    esp_mqtt_client_register_event(mqtt_client, ESP_EVENT_ANY_ID,
                                   mqtt_event_handler, NULL);
    esp_mqtt_client_start(mqtt_client);

    printf("Esperando mensajes en %s...\n\n", MQTT_TOPIC_GATEWAY);

    // Keep the task alive — work happens in the MQTT and pulse tasks.
    while (1) vTaskDelay(portMAX_DELAY);
}
