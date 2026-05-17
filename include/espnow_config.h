#ifndef ESPNOW_CONFIG_H
#define ESPNOW_CONFIG_H

#include "esp_now.h"
#include "esp_wifi.h"

// Canal WiFi para ESP-NOW (1-13)
#define ESPNOW_WIFI_CHANNEL 1

// Fixed values sent by the producer during the end-to-end stack handshake.
// Renamed from PIPELINE_TEST_* to avoid name confusion with `pipeline_service`
// (the YOLO/EasyOCR container).
#define STACK_HANDSHAKE_VALUE_S1  6.0f
#define STACK_HANDSHAKE_VALUE_S2  7.0f

// ESP-NOW topic IDs
#define ESPNOW_TOPIC_HANDSHAKE       0
#define ESPNOW_TOPIC_SENSOR1         1
#define ESPNOW_TOPIC_SENSOR2         2
#define ESPNOW_TOPIC_STACK_ACK       99   // consumer → producer ACK frame

// Estructura de datos que se envía
typedef struct
{
    uint8_t  topic;            // 0=link, 1=sensor1, 2=sensor2, 99=stack ACK
    float    distance_cm;      // Raw distance in cm (kept for debug; -100 if no object)
    uint32_t timestamp;        // Producer's seconds-since-boot
    bool     below_threshold;  // Producer's local decision: true = object close
} espnow_data_t;

// Callback para recibir datos (se debe implementar en el consumidor)
typedef void (*espnow_recv_cb_t)(const uint8_t *mac_addr, const espnow_data_t *data);

/**
 * @brief Inicializa ESP-NOW
 * @return ESP_OK si exitoso
 */
esp_err_t espnow_init(void);

/**
 * @brief Inicializa ESP-NOW como productor
 * @param peer_mac Dirección MAC del consumidor
 * @return ESP_OK si exitoso
 */
esp_err_t espnow_init_producer(const uint8_t *peer_mac);

/**
 * @brief Inicializa ESP-NOW como consumidor
 * @param recv_cb Callback para recibir datos
 * @return ESP_OK si exitoso
 */
esp_err_t espnow_init_consumer(espnow_recv_cb_t recv_cb);

/**
 * @brief Envía datos via ESP-NOW y espera confirmación
 * @param data Datos a enviar
 * @param timeout_ms Tiempo máximo de espera en milisegundos
 * @return ESP_OK si exitoso, ESP_ERR_TIMEOUT si no hubo confirmación
 */
esp_err_t espnow_send_data_sync(const espnow_data_t *data, uint32_t timeout_ms);

/**
 * @brief Envía datos via ESP-NOW (sin esperar confirmación)
 * @param data Datos a enviar
 * @return ESP_OK si exitoso
 */
esp_err_t espnow_send_data(const espnow_data_t *data);

/**
 * @brief Register a receive callback (idempotent; can be called after init_producer).
 */
esp_err_t espnow_register_recv_cb(espnow_recv_cb_t recv_cb);

/**
 * @brief Send a frame to an arbitrary MAC, auto-registering it as a peer if needed.
 *        Used by the consumer to send the stack-handshake ACK back to the producer.
 */
esp_err_t espnow_send_to(const uint8_t *peer_mac, const espnow_data_t *data);

#endif // ESPNOW_CONFIG_H
