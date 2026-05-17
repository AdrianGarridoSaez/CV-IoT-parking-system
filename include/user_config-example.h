#ifndef USER_CONFIG_H
#define USER_CONFIG_H

/* ── Wi-Fi ───────────────────────────────────────────────────────────────── */
#define WIFI_SSID "yourSSID"
#define WIFI_PASS "yourPassword"

/* ── Docker host ─────────────────────────────────────────────────────────── */
/* LAN IP of the machine running Docker Compose (not "localhost" on ESP32). */
#define DOCKER_HOST_IP "XXX.XXX.X.XXX"

/* ── Node identity — set a unique value per physical device ─────────────── */
#define PARKING_NODE_ID "esp32-consumer-1"
/* Each sensor on this node maps to one parking space. */
#define PARKING_SPACE_1_ID "A1" /* sensor_1_cm */
#define PARKING_SPACE_2_ID "A2" /* sensor_2_cm */

/* ── ESP-NOW peer MAC (producer → consumer) ──────────────────────────────── */
/* MAC address of the CONSUMER, used by the producer to address ESP-NOW TX.  */
/* Find it by flashing the consumer and reading "MAC STA" from the monitor.  */
#define CONSUMER_MAC_ADDR {0xXX, 0xXX, 0xXX, 0xXX, 0xXX, 0xXX}

/* Use these to print any mac array: printf(MAC_FMT "\n", MAC_ARGS(mac));    */
#define MAC_FMT "%02X:%02X:%02X:%02X:%02X:%02X"
#define MAC_ARGS(m) (m)[0], (m)[1], (m)[2], (m)[3], (m)[4], (m)[5]

/* ── Occupancy threshold ─────────────────────────────────────────────────── */
/* Distance in cm below which a parking space is considered occupied.        */
/* Must match OCCUPANCY_THRESHOLD_CM in docker/.env.                         */
#define PARKING_THRESHOLD_CM 30.0f

/* ── Refresh cadence ─────────────────────────────────────────────────────── */
/* Period (ms) of a full sensor read + ESP-NOW publish cycle on the producer.*/
/* The dashboard's DASHBOARD_REFRESH_MS in nginx/index.html should match.    */
#define SENSOR_PERIOD_MS 2000

/* ── Gateway barrier ─────────────────────────────────────────────────────── */
/* Default pulse duration (ms) for the gateway LED when a car enters/exits.  */
/* The web_service can override per message by setting "duration_ms" in the  */
/* MQTT payload.                                                              */
#define GATE_OPEN_DURATION_MS 5000

#endif /* USER_CONFIG_H */
