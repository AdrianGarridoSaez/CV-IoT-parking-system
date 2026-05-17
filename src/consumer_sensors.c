#include "consumer.h"
#include "mqtt_config.h"
#include "espnow_config.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mqtt_client.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "CONSUMER";

typedef enum {
    S_BOOT,
    S_MQTT_CONNECTING,
    S_WAITING_HANDSHAKE,   // forwarding only handshake test frames, waiting for web ACK
    S_RUNNING,            // stack handshake verified, all data forwarded
} consumer_state_t;

static esp_mqtt_client_handle_t mqtt_client = NULL;
static volatile consumer_state_t state = S_BOOT;
static volatile bool ack_from_web = false;
static uint8_t producer_mac[6] = {0};
static volatile bool producer_mac_known = false;

static const char *state_str(consumer_state_t s)
{
    switch (s) {
        case S_BOOT:               return "BOOT";
        case S_MQTT_CONNECTING:    return "MQTT_CONNECTING";
        case S_WAITING_HANDSHAKE:   return "WAITING_HANDSHAKE";
        case S_RUNNING:            return "RUNNING";
    }
    return "?";
}

static void set_state(consumer_state_t s)
{
    printf("\n┌─ FSM CONSUMER ────────────────────────┐\n");
    printf("│  %s → %s\n", state_str(state), state_str(s));
    printf("└───────────────────────────────────────┘\n\n");
    state = s;
}

static void send_espnow_ack_to_producer(void)
{
    if (!producer_mac_known) {
        printf("⚠️  No se puede enviar ACK ESP-NOW — MAC del productor desconocida\n");
        return;
    }

    espnow_data_t ack = {
        .topic = ESPNOW_TOPIC_STACK_ACK,
        .distance_cm = 1.0f,
        .timestamp = 0,
    };

    printf("📤 Enviando ACK ESP-NOW al productor %02X:%02X:%02X:%02X:%02X:%02X...\n",
           producer_mac[0], producer_mac[1], producer_mac[2],
           producer_mac[3], producer_mac[4], producer_mac[5]);

    esp_err_t r = espnow_send_to(producer_mac, &ack);
    if (r == ESP_OK)
        printf("✓ ACK enviado al productor\n\n");
    else
        printf("✗ Error enviando ACK al productor (%s)\n\n", esp_err_to_name(r));
}

static void consumer_mqtt_event_handler(void *handler_args, esp_event_base_t base,
                                        int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)base;

    switch ((esp_mqtt_event_id_t)event_id)
    {
    case MQTT_EVENT_CONNECTED:
        esp_mqtt_client_subscribe(mqtt_client, MQTT_TOPIC_ACK, 1);
        printf("✓ MQTT conectado — suscrito a %s\n", MQTT_TOPIC_ACK);
        // Announce our presence (retained, QoS 1). LWT is set in consumer_task().
        esp_mqtt_client_publish(mqtt_client, "status/consumer",
                                "{\"online\":true}", 0, 1, 1);
        // Only step the FSM on the FIRST connection. Reconnects must not
        // demote us back to WAITING_HANDSHAKE if we've already verified.
        if (state == S_MQTT_CONNECTING)
            set_state(S_WAITING_HANDSHAKE);
        else if (state == S_RUNNING)
            printf("   (Reconexión MQTT — FSM permanece en RUNNING)\n");
        break;

    case MQTT_EVENT_DISCONNECTED:
        // Do NOT change the FSM state on transient disconnects. The MQTT
        // client retries automatically; our verification is still valid.
        printf("⚠️  MQTT desconectado (FSM=%s — el cliente reintentará)\n", state_str(state));
        break;

    case MQTT_EVENT_DATA: {
        esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;
        if ((int)strlen(MQTT_TOPIC_ACK) == event->topic_len &&
            strncmp(event->topic, MQTT_TOPIC_ACK, event->topic_len) == 0)
        {
            if (!ack_from_web) {
                ack_from_web = true;
                printf("\n✅ Stack handshake verificado — ACK del dashboard recibido\n");
                send_espnow_ack_to_producer();
                set_state(S_RUNNING);
            }
        }
        break;
    }

    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "Error MQTT");
        break;

    default:
        break;
    }
}

// Called from ESP-NOW RX context for every frame from the producer
void espnow_data_received(const uint8_t *mac_addr, const espnow_data_t *data)
{
    // Cache producer MAC the first time we see a frame
    if (!producer_mac_known) {
        memcpy(producer_mac, mac_addr, 6);
        producer_mac_known = true;
        printf("📌 MAC del productor aprendida: %02X:%02X:%02X:%02X:%02X:%02X\n",
               mac_addr[0], mac_addr[1], mac_addr[2],
               mac_addr[3], mac_addr[4], mac_addr[5]);
    }

    // ESP-NOW link handshake — never goes to MQTT
    if (data->topic == ESPNOW_TOPIC_HANDSHAKE) {
        printf("🤝 HANDSHAKE ESP-NOW recibido (enlace OK)\n\n");
        return;
    }

    bool is_test = (data->topic == ESPNOW_TOPIC_SENSOR1 && data->distance_cm == STACK_HANDSHAKE_VALUE_S1) ||
                   (data->topic == ESPNOW_TOPIC_SENSOR2 && data->distance_cm == STACK_HANDSHAKE_VALUE_S2);

    // ── FSM GATE ────────────────────────────────────────────────────
    // In WAITING_HANDSHAKE, we only forward test frames; real data is dropped
    if (state == S_WAITING_HANDSHAKE && !is_test) {
        printf("⏸  [BLOQUEADO] Sensor%d=%.2f cm (esperando ACK del handshake)\n",
               data->topic, data->distance_cm);
        return;
    }
    if (state == S_BOOT || state == S_MQTT_CONNECTING) {
        printf("⏸  [BLOQUEADO] FSM=%s — MQTT aún no listo\n", state_str(state));
        return;
    }

    // ── MIST-COMPUTING SINK ─────────────────────────────────────────
    // The producer now does the threshold comparison locally and sends us
    // the boolean result. We just log it. MQTT publishing of distances is
    // done directly by the producer for debugging visibility on the dashboard.
    const char *tag = is_test ? "🔬 TEST " : "📡 REAL ";
    printf("%s Sensor%d  distance=%.2f cm  below_threshold=%s  →  %s\n",
           tag,
           data->topic,
           data->distance_cm,
           data->below_threshold ? "true"  : "false",
           data->below_threshold ? "🅿️  OCUPADO" : "🟢 LIBRE");
}

void consumer_task(void)
{
    esp_log_level_set("mqtt_client", ESP_LOG_NONE);
    esp_log_level_set("TRANSPORT_BASE", ESP_LOG_NONE);
    esp_log_level_set("esp-tls", ESP_LOG_NONE);
    esp_log_level_set("TRANSPORT", ESP_LOG_NONE);
    esp_log_level_set("ESPNOW", ESP_LOG_WARN);

    printf("\n═══════════════════════════════════════════════════════\n");
    printf("  CONSUMIDOR — ESP-NOW + MQTT + FSM\n");
    printf("  Broker: %s\n", BROKER_URI);
    printf("═══════════════════════════════════════════════════════\n");

    set_state(S_MQTT_CONNECTING);
    printf("Inicializando cliente MQTT...\n");

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = BROKER_URI,
        .credentials.client_id = MQTT_CLIENT_ID,
        .session.keepalive = 120,
        .session.last_will.topic   = "status/consumer",
        .session.last_will.msg     = "{\"online\":false}",
        .session.last_will.msg_len = sizeof("{\"online\":false}") - 1,
        .session.last_will.qos     = 1,
        .session.last_will.retain  = 1,
        .network.timeout_ms = 10000,
        .network.reconnect_timeout_ms = 5000,
        // refresh_connection_after_ms intentionally NOT set —
        // the previous 60000 forced a reconnect every minute.
    };

    mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    if (mqtt_client == NULL) {
        printf("✗ No se pudo inicializar el cliente MQTT\n");
        return;
    }

    esp_mqtt_client_register_event(mqtt_client, ESP_EVENT_ANY_ID,
                                   consumer_mqtt_event_handler, NULL);
    esp_mqtt_client_start(mqtt_client);

    printf("Esperando conexión MQTT y datos via ESP-NOW...\n\n");

    while (1) {
        vTaskDelay(portMAX_DELAY);
    }
}
