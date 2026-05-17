# System architecture

End-to-end IoT pipeline for two HC-SR04 parking-space sensors plus a
license-plate camera input. **Three ESP32 boards** do edge sensing,
decision-making ("mist computing"), and barrier simulation. A 5-container
Docker stack does brokering, persistence, plate recognition, and
visualization.

## Components at a glance

| #   | Component         | Where it runs    | Language       | Port  |
|-----|-------------------|------------------|----------------|-------|
| 1   | ESP32 producer    | bare metal       | C (ESP-IDF)    | —     |
| 2   | ESP32 consumer    | bare metal       | C (ESP-IDF)    | —     |
| 3   | ESP32 gateway     | bare metal       | C (ESP-IDF)    | —     |
| 4   | Mosquitto broker  | Docker container | (image)        | 1883 / 9001 |
| 5   | mqtt_bridge       | Docker container | Python 3.11    | 5002  |
| 6   | db_service        | Docker container | Python 3 + SQLite | 5001 |
| 7   | pipeline_service  | Docker container | Python 3 + YOLO + EasyOCR | 5000 |
| 8   | web_service       | Docker container | Python 3 (Flask) | 8080 |

## Three protocols, three layers

```
┌──────────────────────────────────────────────────────────────────────────┐
│ Edge layer                                                               │
│   ESP-NOW (radio)  — point-to-point, low-latency, no infrastructure      │
│                      Used for: producer→consumer bool flag,              │
│                                consumer→producer stack-handshake ACK            │
└──────────────────────────────────────────────────────────────────────────┘
┌──────────────────────────────────────────────────────────────────────────┐
│ Aggregation layer                                                        │
│   MQTT/TCP        — pub/sub, retained messages for handshakes/state      │
│                      Used for: producer publishes raw distance,          │
│                                mqtt_bridge subscribes + ACKs,            │
│                                consumer subscribes to sensors/ack,       │
│                                web publishes gateway/open,               │
│                                gateway subscribes to gateway/open        │
└──────────────────────────────────────────────────────────────────────────┘
┌──────────────────────────────────────────────────────────────────────────┐
│ Backend layer                                                            │
│   HTTP (REST/JSON) — between Docker services and to the browser          │
│                      Used for: web → pipeline (POST /scan),              │
│                                web → db   (proxy of /api/*),             │
│                                mqtt_bridge → db (POST /spaces/<id>),     │
│                                web → mqtt_bridge (GET /data via proxy)   │
└──────────────────────────────────────────────────────────────────────────┘
```

## Full data flow

```
                 ┌────────────────────────────────┐
                 │  ESP32 PRODUCER (edge node)    │
                 │  • 2× HC-SR04 ultrasonic       │
                 │  • 4× LED (OCCUPIED/FREE × 2)  │
                 │  • Local threshold comparison  │
                 └────────────┬─────────────┬─────┘
                              │             │
                       ESP-NOW│             │ MQTT (publish)
                       bool   │             │ raw distance
                       flag + │             │ + below_threshold
                       idx    │             │
                              ▼             ▼
              ┌────────────────────────────────────────────────────┐
              │   ESP32 CONSUMER                Mosquitto broker   │
              │   • Receives ESP-NOW            (Docker, :1883)    │
              │   • Prints decision             ▲    ▲             │
              │   • Subscribes /ack             │    │             │
              │   • Sends ESP-NOW ACK back──────│────┘             │
              └──────────────────┬──────────────┘                  │
                                 │  MQTT sub                       │
                                 │  sensors/ack                    │
                                 ▼                                 │
                          ┌──────────────────────────────────┐     │
                          │  mqtt_bridge (Docker, :5002)     │◀────┘
                          │  • Subscribes sensors/#          │
                          │  • Publishes sensors/ack         │
                          │  • Maps sensor → space_id        │
                          │  • Maintains live history        │
                          └────┬─────────────────────┬───────┘
                               │ HTTP POST           │ GET /data
                               │ /spaces/A1, /A2     │ (history)
                               ▼                     │
                          ┌──────────────────┐       │
                          │ db_service       │       │
                          │ (Docker, :5001)  │       │
                          │ SQLite, 4 tables │       │
                          └────┬─────────────┘       │
                               │ HTTP                │
                               │ (proxied)           │
                               ▼                     ▼
       browser ──HTTP─▶  ┌─────────────────────────────────┐    HTTP    ┌──────────────────┐
       :8080            │   web_service (Docker, :8080)    │──────────▶│ pipeline_service │
                        │   • Dashboard HTML/JS            │  POST     │ YOLO+EasyOCR     │
                        │   • Thin /api/* proxies          │  /scan    │ (Docker, :5000)  │
                        └──────────────────────────────────┘            └──────────────────┘
```

## Authority split

Two independent state tracks, intentionally decoupled:

| State                       | Owner            | Updated by                           | Surface                  |
|-----------------------------|------------------|--------------------------------------|--------------------------|
| `space_state.occupied`      | **Sensor**       | `mqtt_bridge → POST /spaces/<id>`    | Tile colour on dashboard |
| `active_visits.space_id`    | **Camera**       | `web → POST /api/scan` / exit        | "Active Cars" table      |

When they **disagree** (e.g. plate scanned to A1 but the car hasn't physically
arrived yet, so the sensor says free), the dashboard shows that visually:
the tile stays green but the plate label appears on it. Once the car arrives,
the sensor flips and the tile turns red. The plate stays bound until the user
explicitly clicks *Exit* — regardless of what the sensor sees.

## Port map

| Port | Container        | Protocol       | Exposed to host? | Purpose                                                |
|------|------------------|----------------|------------------|--------------------------------------------------------|
| 1883 | mosquitto        | TCP (MQTT)     | yes              | ESP32 ↔ broker, bridge ↔ broker, manual debug clients  |
| 9001 | mosquitto        | TCP (WS)       | yes              | MQTT-over-WebSocket (for future browser clients)       |
| 5000 | pipeline         | HTTP/REST      | yes (debug)      | `POST /scan`, `GET /health`                            |
| 5001 | db               | HTTP/REST      | yes (debug)      | DB CRUD endpoints                                      |
| 5002 | mqtt_bridge      | HTTP/REST      | no (internal)    | `GET /data`, `GET /health`                             |
| 8080 | web              | HTTP           | yes              | Dashboard + `/api/*` proxies                           |

## MQTT topics

| Topic                  | Direction (publisher → subscriber)          | Payload                                                                | Retained |
|------------------------|---------------------------------------------|------------------------------------------------------------------------|----------|
| `sensors/posicion1`    | ESP32 producer → broker → mqtt_bridge       | `{"value":<float cm>, "below_threshold":<bool>, "timestamp":<int>}`    | yes (QoS 1) |
| `sensors/posicion2`    | ESP32 producer → broker → mqtt_bridge       | same shape                                                              | yes (QoS 1) |
| `sensors/ack`          | mqtt_bridge → broker → ESP32 consumer       | `{"ready":true, "timestamp":"<ISO>"}`                                  | yes (QoS 1) |
| `gateway/open`         | web_service → broker → ESP32 gateway        | `{"action":"entry"\|"exit", "plate":"…", "space_id":"…", "duration_ms":5000}` | no (QoS 1) |
| `status/producer`      | ESP32 producer → broker → mqtt_bridge       | `{"online":true\|false}`                                                | yes (QoS 1) + LWT |
| `status/consumer`      | ESP32 consumer → broker → mqtt_bridge       | same                                                                    | yes (QoS 1) + LWT |
| `status/gateway`       | ESP32 gateway  → broker → mqtt_bridge       | same                                                                    | yes (QoS 1) + LWT |
| `status/bridge`        | mqtt_bridge → broker (self-publish)         | same                                                                    | yes (QoS 1) + LWT |
| `status/web`           | web_service → broker (one-shot on boot)     | same                                                                    | yes (QoS 1), no LWT |

### Component presence (`status/+`)

Every long-lived MQTT participant publishes its own retained
`status/<role>` topic on `MQTT_EVENT_CONNECTED` and registers a **Last Will
and Testament**: if the broker loses their TCP connection ungracefully, it
auto-publishes `{"online":false}` on their behalf. `web_service` is the
exception — it uses one-shot `paho.publish.single()` calls so it can only
announce *online*, not *offline*.

The bridge subscribes to `status/+`, aggregates the latest payload per
role, and exposes it under `/data["components"]`. The dashboard renders a
row of green / red / grey badges (one per role) at the top of the live-
sensor section.

## ESP-NOW frame

```c
typedef struct {
    uint8_t  topic;            // 0=link, 1=sensor 1, 2=sensor 2, 99=stack ACK
    float    distance_cm;      // raw cm (-100 if no object). Kept for debug.
    uint32_t timestamp;        // seconds since producer boot
    bool     below_threshold;  // PRODUCER's local decision — the mist-computing payload
} espnow_data_t;
```

## Control logic — finite state machines

Both ESP32 roles are driven by an explicit FSM whose transitions are
printed to the serial console. The system reaches "live" only when **both**
FSMs are in `S_RUNNING`.

### Producer FSM

```
              ┌──────────────────────────────────┐
              │           S_BOOT                 │
              └──────────────┬───────────────────┘
                             │ enter producer_task()
                             ▼
              ┌──────────────────────────────────┐
              │     S_ESPNOW_HANDSHAKE           │◀──┐
              │  send topic=0 frame to consumer  │   │ no
              └──────────────┬───────────────────┘───┘ ACK
                             │ ESP-NOW send_data_sync
                             │ returns ESP_OK
                             ▼
              ┌──────────────────────────────────┐
              │      S_STACK_HANDSHAKE             │◀──┐
              │  loop:                           │   │ no
              │   • send (topic=1, val=6.0)      │───┘ ACK
              │   • send (topic=2, val=7.0)      │     yet
              │   • publish same to MQTT         │
              │   • vTaskDelay(2 s)              │
              │  HC-SR04 + LEDs NOT initialized  │
              └──────────────┬───────────────────┘
                             │ ESP-NOW frame with
                             │ topic=99 received
                             ▼
              ┌──────────────────────────────────┐
              │          S_RUNNING               │
              │  • set_gpio_config_dual_sensors()│
              │  • set_gpio_config_leds()        │
              │  • ultrasonic_init() × 2         │
              │  • loop every SENSOR_PERIOD_MS:  │
              │     - measure_cm(S1)             │
              │     - acoustic gap               │
              │     - measure_cm(S2)             │
              │     - threshold compare → LEDs   │
              │     - espnow_send(both)          │
              │     - mqtt_publish(both)         │
              └──────────────────────────────────┘
```

### Consumer FSM

```
              ┌──────────────────────────────────┐
              │           S_BOOT                 │
              └──────────────┬───────────────────┘
                             │ enter consumer_task()
                             ▼
              ┌──────────────────────────────────┐
              │      S_MQTT_CONNECTING           │
              │  • init esp_mqtt_client          │
              │  • all ESP-NOW frames DROPPED    │
              └──────────────┬───────────────────┘
                             │ MQTT_EVENT_CONNECTED
                             │ + subscribe(sensors/ack)
                             ▼
              ┌──────────────────────────────────┐
              │      S_WAITING_HANDSHAKE         │◀──┐
              │  • forward test frames only      │   │ no ACK
              │  • DROP real-value frames        │───┘ from
              │  • idempotent: ack_from_web flag │     web
              └──────────────┬───────────────────┘
                             │ MQTT_EVENT_DATA on sensors/ack
                             │  → send_espnow_ack_to_producer()
                             ▼
              ┌──────────────────────────────────┐
              │          S_RUNNING               │
              │  • prints bool flag for every    │
              │    incoming frame                │
              │  • sticky: MQTT reconnects don't │
              │    demote back to WAITING        │
              └──────────────────────────────────┘
```

## End-to-end stack handshake

The system never publishes real sensor measurements until the whole chain
has been verified with the fixed test values
`STACK_HANDSHAKE_VALUE_S1 = 6.0` and `STACK_HANDSHAKE_VALUE_S2 = 7.0`. The
handshake travels both ways:

1. Producer boots → `S_ESPNOW_HANDSHAKE` (retry until consumer ACKs the link).
2. Producer → `S_STACK_HANDSHAKE`. Sends `(topic=1, val=6.0)` and
   `(topic=2, val=7.0)` over ESP-NOW **and** publishes the same to MQTT.
3. Consumer receives the test frames but does not publish anything to MQTT
   (the mqtt_bridge does that on the producer side).
4. `mqtt_bridge` sees `value=6.0` on `posicion1` AND `value=7.0` on
   `posicion2` and publishes `{"ready":true}` to `sensors/ack` (retained,
   QoS 1).
5. Consumer receives the ACK over MQTT, sends an ESP-NOW frame with
   `topic=99` (`ESPNOW_TOPIC_STACK_ACK`) back to the producer (the consumer
   learned the producer's MAC from the first received frame).
6. Producer receives the ESP-NOW ACK → `S_RUNNING` → initialises HC-SR04
   and LEDs → real measurements start flowing.

If any link is broken, the producer's loop keeps re-sending test values
indefinitely. The dashboard shows "⏳ Verificando handshake del stack..."
until the ACK flows; then it switches to "✅ Stack handshake verificado".

> **Naming note.** The "stack handshake" was previously called
> `pipeline_test` in code and docs. It was renamed to disambiguate from
> `pipeline_service` (the YOLO/EasyOCR container). All identifiers now use
> `STACK_HANDSHAKE_*` / `S_STACK_HANDSHAKE` / `S_WAITING_HANDSHAKE` /
> `data["handshake"]`.

## All configurable parameters

Everything user-tunable lives in [`include/user_config.h`](../include/user_config.h):

| Macro                    | Default                            | Meaning                                                |
|--------------------------|------------------------------------|--------------------------------------------------------|
| `WIFI_SSID`              | `"iPhone del Bicho"`               | WiFi network both ESP32s join                          |
| `WIFI_PASS`              | `"vinicius"`                       | WiFi password                                          |
| `DOCKER_HOST_IP`         | `"172.20.10.2"`                    | LAN IP of the Docker host (the broker)                 |
| `PARKING_NODE_ID`        | `"esp32-consumer-1"`               | Identity for multi-node deployments (reserved)         |
| `PARKING_SPACE_1_ID`     | `"A1"`                             | Logical name of spot 1 (matches `SPACE_FOR_S1`)         |
| `PARKING_SPACE_2_ID`     | `"A2"`                             | Logical name of spot 2 (matches `SPACE_FOR_S2`)         |
| `CONSUMER_MAC_ADDR`      | `{0xC0,0x49,0xEF,0x08,0xD6,0xCC}`  | ESP-NOW destination for the producer                   |
| `PARKING_THRESHOLD_CM`   | `30.0f`                            | distance < threshold → "OCCUPIED"                      |
| `SENSOR_PERIOD_MS`       | `2000`                             | Full read+publish cycle period on the producer         |
| `GATE_OPEN_DURATION_MS`  | `5000`                             | Default pulse length on the gateway when no `duration_ms` in the message |

Docker-compose env vars worth knowing (in [`services/docker-compose.yaml`](../services/docker-compose.yaml)):

| Service       | Env var               | Default              | Meaning                                              |
|---------------|-----------------------|----------------------|------------------------------------------------------|
| `db`          | `PARKING_SPACES`      | `"A1,A2"`            | Comma-separated list of valid spot IDs               |
| `mqtt_bridge` | `SPACE_FOR_S1`        | `"A1"`               | Maps sensor 1 → space ID                             |
| `mqtt_bridge` | `SPACE_FOR_S2`        | `"A2"`               | Maps sensor 2 → space ID                             |
| `mqtt_bridge` | `TZ`                  | `"Europe/Madrid"`    | Local timezone for chart labels                      |
| `web`         | `PIPELINE_URL`        | `http://pipeline:5000` | Where the web service POSTs scans                    |
| `web`         | `DB_URL`              | `http://db:5001`     | Where the web service queries spaces/plates           |
| `web`         | `BRIDGE_URL`          | `http://mqtt_bridge:5002` | Where the web service queries sensor history         |
| `web`         | `MQTT_BROKER_HOST`    | `mosquitto`           | Broker to which `gateway/open` is published          |
| `web`         | `GATEWAY_TOPIC`       | `gateway/open`        | Topic the web fires on scan / exit                   |
| `web`         | `GATE_DURATION_MS`    | `5000`                | Pulse duration sent in the payload                   |
