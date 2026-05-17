#include "producer.h"
#include "espnow_config.h"
#include "mqtt_config.h"
#include "user_config.h"
#include "ultrasonic.h"
#include "gpio_config.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mqtt_client.h"
#include <stdio.h>
#include <string.h>
#include <sys/time.h>

static const char *TAG = "PRODUCER";

#define ERROR_THRESHOLD 3

typedef enum
{
    S_BOOT,
    S_ESPNOW_HANDSHAKE,
    S_STACK_HANDSHAKE, // sending fixed 6.0 / 7.0, waiting for ACK
    S_RUNNING,       // ACK received, sending real sensor data
} producer_state_t;

static volatile producer_state_t state = S_BOOT;
static volatile bool ack_received = false;
static esp_mqtt_client_handle_t mqtt_client = NULL;
static volatile bool mqtt_connected = false;

static const char *state_str(producer_state_t s)
{
    switch (s)
    {
    case S_BOOT:               return "BOOT";
    case S_ESPNOW_HANDSHAKE:   return "ESPNOW_HANDSHAKE";
    case S_STACK_HANDSHAKE:      return "STACK_HANDSHAKE";
    case S_RUNNING:            return "RUNNING";
    }
    return "?";
}

static void set_state(producer_state_t s)
{
    printf("\n┌─ FSM PRODUCER ────────────────────────┐\n");
    printf("│  %s → %s\n", state_str(state), state_str(s));
    printf("└───────────────────────────────────────┘\n\n");
    state = s;
}

// Receive callback — runs when consumer sends the ESP-NOW ACK back
static void producer_espnow_recv(const uint8_t *mac_addr, const espnow_data_t *data)
{
    if (data->topic == ESPNOW_TOPIC_STACK_ACK)
    {
        printf("📨 [PRODUCER] ACK ESP-NOW recibido de " MAC_FMT "\n", MAC_ARGS(mac_addr));
        ack_received = true;
    }
}

#define STATUS_TOPIC_PRODUCER  "status/producer"
#define STATUS_ONLINE_PAYLOAD  "{\"online\":true}"
#define STATUS_OFFLINE_PAYLOAD "{\"online\":false}"

static void producer_mqtt_event_handler(void *handler_args, esp_event_base_t base,
                                        int32_t event_id, void *event_data)
{
    (void)handler_args; (void)base; (void)event_data;

    switch ((esp_mqtt_event_id_t)event_id)
    {
    case MQTT_EVENT_CONNECTED:
        mqtt_connected = true;
        printf("✓ [PRODUCER] MQTT conectado al broker\n");
        // Announce our presence (retained, QoS 1). The Last Will (configured
        // below in producer_mqtt_init) takes over if we crash.
        esp_mqtt_client_publish(mqtt_client, STATUS_TOPIC_PRODUCER,
                                STATUS_ONLINE_PAYLOAD, 0, 1, 1);
        break;
    case MQTT_EVENT_DISCONNECTED:
        mqtt_connected = false;
        printf("⚠️  [PRODUCER] MQTT desconectado\n");
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "MQTT error");
        break;
    default:
        break;
    }
}

static void producer_mqtt_init(void)
{
    esp_log_level_set("mqtt_client",    ESP_LOG_NONE);
    esp_log_level_set("TRANSPORT_BASE", ESP_LOG_NONE);
    esp_log_level_set("esp-tls",        ESP_LOG_NONE);
    esp_log_level_set("TRANSPORT",      ESP_LOG_NONE);

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri      = BROKER_URI,
        .credentials.client_id   = "esp32-producer",
        .session.keepalive       = 120,
        .session.last_will.topic = STATUS_TOPIC_PRODUCER,
        .session.last_will.msg   = STATUS_OFFLINE_PAYLOAD,
        .session.last_will.msg_len = sizeof(STATUS_OFFLINE_PAYLOAD) - 1,
        .session.last_will.qos   = 1,
        .session.last_will.retain = 1,
        .network.timeout_ms      = 10000,
        .network.reconnect_timeout_ms = 5000,
    };
    mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    if (mqtt_client == NULL) {
        printf("✗ [PRODUCER] No se pudo inicializar el cliente MQTT\n");
        return;
    }
    esp_mqtt_client_register_event(mqtt_client, ESP_EVENT_ANY_ID,
                                   producer_mqtt_event_handler, NULL);
    esp_mqtt_client_start(mqtt_client);
}

static void mqtt_publish_distance(int sensor_idx, float distance_cm, bool below_threshold, uint32_t timestamp)
{
    if (mqtt_client == NULL || !mqtt_connected) return;

    const char *topic = (sensor_idx == 1) ? MQTT_TOPIC_SENSOR1 : MQTT_TOPIC_SENSOR2;
    char payload[160];
    snprintf(payload, sizeof(payload),
             "{\"value\":%.2f,\"below_threshold\":%s,\"timestamp\":%lu}",
             distance_cm, below_threshold ? "true" : "false", (unsigned long)timestamp);
    esp_mqtt_client_publish(mqtt_client, topic, payload, 0, 1, 1);
}

static const char *err_to_str(esp_err_t err)
{
    if (err == ESP_OK) return "OK";
    if (err == ESP_ERR_ULTRASONIC_PING) return "PING_BUSY";
    if (err == ESP_ERR_ULTRASONIC_PING_TIMEOUT) return "PING_TIMEOUT";
    if (err == ESP_ERR_ULTRASONIC_ECHO_TIMEOUT) return "ECHO_TIMEOUT";
    return "UNKNOWN";
}

static void send_test_round(int round_num)
{
    espnow_data_t frame = { .timestamp = 0, .below_threshold = false };

    printf("[Handshake %d] Enviando S1=%.0f, S2=%.0f...\n",
           round_num, STACK_HANDSHAKE_VALUE_S1, STACK_HANDSHAKE_VALUE_S2);

    frame.topic = ESPNOW_TOPIC_SENSOR1;
    frame.distance_cm = STACK_HANDSHAKE_VALUE_S1;
    espnow_send_data_sync(&frame, 3000);
    mqtt_publish_distance(1, STACK_HANDSHAKE_VALUE_S1, false, 0);
    vTaskDelay(pdMS_TO_TICKS(300));

    frame.topic = ESPNOW_TOPIC_SENSOR2;
    frame.distance_cm = STACK_HANDSHAKE_VALUE_S2;
    espnow_send_data_sync(&frame, 3000);
    mqtt_publish_distance(2, STACK_HANDSHAKE_VALUE_S2, false, 0);
}

void producer_task(void)
{
    esp_log_level_set("wifi", ESP_LOG_WARN);
    esp_log_level_set("ESPNOW", ESP_LOG_WARN);

    printf("\n═══════════════════════════════════════════════════════\n");
    printf("  PRODUCTOR — DUAL HC-SR04 + LEDs + MQTT + FSM\n");
    printf("  Sensor 1: GPIO19(TRIG) GPIO21(ECHO)\n");
    printf("  Sensor 2: GPIO22(TRIG) GPIO23(ECHO)\n");
    printf("  LEDs S1:  GPIO%d(OCCUPIED) GPIO%d(FREE)\n", LED_S1_OCCUPIED_PIN, LED_S1_FREE_PIN);
    printf("  LEDs S2:  GPIO%d(OCCUPIED) GPIO%d(FREE)\n", LED_S2_OCCUPIED_PIN, LED_S2_FREE_PIN);
    printf("  Threshold: %.1f cm (mist computing on producer)\n", PARKING_THRESHOLD_CM);
    printf("  MQTT broker: %s\n", BROKER_URI);
    printf("═══════════════════════════════════════════════════════\n");

    // Initialize LEDs immediately so we can blink them through the FSM stages
    set_gpio_config_leds();

    set_state(S_ESPNOW_HANDSHAKE);
    vTaskDelay(pdMS_TO_TICKS(500));

    // Register ESP-NOW receive callback so we can hear the consumer's ACK
    espnow_register_recv_cb(producer_espnow_recv);

    // Bring up the MQTT client. It runs in its own task and connects asynchronously;
    // we don't block on it — publishes will simply no-op until connected.
    printf("Inicializando cliente MQTT...\n");
    producer_mqtt_init();

    // ── S_ESPNOW_HANDSHAKE ──────────────────────────────────────────
    // Retry until the link to the consumer is verified. Without ESP-NOW we
    // cannot complete the mist-computing data flow, so do NOT advance to
    // STACK_HANDSHAKE (otherwise MQTT publishes would spuriously light up the
    // dashboard as "verified" even with the consumer offline).
    espnow_data_t handshake = {
        .topic = ESPNOW_TOPIC_HANDSHAKE,
        .distance_cm = 42.0f,
        .timestamp = 0,
        .below_threshold = false,
    };

    int hs_attempt = 0;
    while (1)
    {
        hs_attempt++;
        printf("🤝 Handshake ESP-NOW intento %d → " MAC_FMT "...\n",
               hs_attempt, MAC_ARGS(((uint8_t[6])CONSUMER_MAC_ADDR)));
        esp_err_t ret = espnow_send_data_sync(&handshake, 5000);
        if (ret == ESP_OK) {
            printf("✓ Handshake ESP-NOW OK (intento %d)\n", hs_attempt);
            break;
        }
        printf("✗ Handshake fallido (%s). Reintentando en 2s...\n", esp_err_to_name(ret));
        if (hs_attempt == 3) {
            printf("\n⚠️  El consumidor no responde tras %d intentos.\n", hs_attempt);
            printf("    Causas comunes:\n");
            printf("    1. El consumidor no está alimentado o no terminó de bootear.\n");
            printf("    2. CONSUMER_MAC_ADDR en user_config.h es incorrecto.\n");
            printf("       (debe ser la MAC del OTRO ESP32, no la de este)\n");
            printf("    3. Producer y consumer están en redes WiFi distintas\n");
            printf("       (ESP-NOW requiere el mismo canal WiFi).\n\n");
        }
        vTaskDelay(pdMS_TO_TICKS(2000));
    }

    vTaskDelay(pdMS_TO_TICKS(500));

    // ── S_STACK_HANDSHAKE ─────────────────────────────────────────────
    set_state(S_STACK_HANDSHAKE);
    printf("Enviando valores de prueba (S1=%.0f, S2=%.0f) por ESP-NOW + MQTT cada 2s hasta recibir ACK...\n",
           STACK_HANDSHAKE_VALUE_S1, STACK_HANDSHAKE_VALUE_S2);
    printf("Verifica el dashboard en http://" DOCKER_HOST_IP ":8080\n\n");

    int round = 0;
    while (!ack_received)
    {
        round++;
        send_test_round(round);
        vTaskDelay(pdMS_TO_TICKS(2000));
        if (round % 5 == 0)
            printf("⏳ Aún esperando ACK del handshake (ronda %d)...\n", round);
    }

    // ── S_RUNNING ───────────────────────────────────────────────────
    set_state(S_RUNNING);
    printf("🟢 Stack handshake confirmado — iniciando sensores reales\n\n");

    set_gpio_config_dual_sensors();
    ultrasonic_sensor_t sensor1 = { .trigger_pin = TRIG1_PIN, .echo_pin = ECHO1_PIN };
    ultrasonic_sensor_t sensor2 = { .trigger_pin = TRIG2_PIN, .echo_pin = ECHO2_PIN };
    ultrasonic_init(&sensor1);
    ultrasonic_init(&sensor2);

    printf("✓ Sensores ultrasónicos inicializados\n\n");
    vTaskDelay(pdMS_TO_TICKS(500));

    uint8_t error_count_s1 = 0, error_count_s2 = 0;
    float last_valid_s1 = 0.0f, last_valid_s2 = 0.0f;
    bool object_present_s1 = true, object_present_s2 = true;

    const TickType_t SENSOR_GAP_TICKS = pdMS_TO_TICKS(SENSOR_PERIOD_MS / 2);
    TickType_t last_wake = xTaskGetTickCount();

    while (1)
    {
        // ── SENSOR 1 ────────────────────────────────────────────
        uint32_t distance_cm_s1;
        esp_err_t err_s1 = ultrasonic_measure_cm(&sensor1, 400, &distance_cm_s1);
        float posicion_s1;

        if (err_s1 == ESP_OK) {
            posicion_s1 = (float)distance_cm_s1;
            last_valid_s1 = posicion_s1;
            error_count_s1 = 0;
            if (!object_present_s1) { ESP_LOGI(TAG, "[S1] reaparecido: %.2f cm", posicion_s1); object_present_s1 = true; }
        } else {
            error_count_s1++;
            ESP_LOGW(TAG, "[S1] %s — %d/%d", err_to_str(err_s1), error_count_s1, ERROR_THRESHOLD);
            if (error_count_s1 >= ERROR_THRESHOLD) {
                posicion_s1 = -100.0f;
                if (object_present_s1) { ESP_LOGE(TAG, "[S1] objeto perdido"); object_present_s1 = false; }
            } else {
                posicion_s1 = last_valid_s1;
            }
        }
        vTaskDelay(SENSOR_GAP_TICKS);

        // ── SENSOR 2 ────────────────────────────────────────────
        uint32_t distance_cm_s2;
        esp_err_t err_s2 = ultrasonic_measure_cm(&sensor2, 400, &distance_cm_s2);
        float posicion_s2;

        if (err_s2 == ESP_OK) {
            posicion_s2 = (float)distance_cm_s2;
            last_valid_s2 = posicion_s2;
            error_count_s2 = 0;
            if (!object_present_s2) { ESP_LOGI(TAG, "[S2] reaparecido: %.2f cm", posicion_s2); object_present_s2 = true; }
        } else {
            error_count_s2++;
            ESP_LOGW(TAG, "[S2] %s — %d/%d", err_to_str(err_s2), error_count_s2, ERROR_THRESHOLD);
            if (error_count_s2 >= ERROR_THRESHOLD) {
                posicion_s2 = -100.0f;
                if (object_present_s2) { ESP_LOGE(TAG, "[S2] objeto perdido"); object_present_s2 = false; }
            } else {
                posicion_s2 = last_valid_s2;
            }
        }

        // ── MIST COMPUTING: threshold comparison + LEDs ─────────
        // -100 (no object) is treated as "far" (FREE LED on).
        bool below_s1 = (posicion_s1 > 0.0f) && (posicion_s1 < PARKING_THRESHOLD_CM);
        bool below_s2 = (posicion_s2 > 0.0f) && (posicion_s2 < PARKING_THRESHOLD_CM);
        leds_set_for_sensor(1, below_s1);
        leds_set_for_sensor(2, below_s2);

        // ── PUBLISH ────────────────────────────────────────────
        struct timeval tv;
        gettimeofday(&tv, NULL);
        uint32_t ts = (uint32_t)tv.tv_sec;

        // ESP-NOW carries the BOOL flag (mist-computing result)
        espnow_data_t frame;
        frame.timestamp       = ts;
        frame.topic           = ESPNOW_TOPIC_SENSOR1;
        frame.distance_cm     = posicion_s1;
        frame.below_threshold = below_s1;
        printf("📡 [S1: %.2f cm  → %s] ", posicion_s1, below_s1 ? "OCUPADO" : "LIBRE  ");
        printf("%s\n", espnow_send_data_sync(&frame, 5000) == ESP_OK ? "✓ ESP-NOW" : "✗ ESP-NOW");

        // MQTT carries the RAW distance + flag (for dashboard + debugging)
        mqtt_publish_distance(1, posicion_s1, below_s1, ts);

        frame.topic           = ESPNOW_TOPIC_SENSOR2;
        frame.distance_cm     = posicion_s2;
        frame.below_threshold = below_s2;
        printf("📡 [S2: %.2f cm  → %s] ", posicion_s2, below_s2 ? "OCUPADO" : "LIBRE  ");
        printf("%s\n", espnow_send_data_sync(&frame, 5000) == ESP_OK ? "✓ ESP-NOW" : "✗ ESP-NOW");

        mqtt_publish_distance(2, posicion_s2, below_s2, ts);

        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(SENSOR_PERIOD_MS));
    }
}
