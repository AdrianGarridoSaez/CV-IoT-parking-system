# Protocols, ports & networking — the IoT reference

This is the single source of truth for **how the pieces talk to each other**:
the protocol stack, every port, every message format, the addressing model,
QoS / retention / Last-Will semantics, timing budgets, and the reliability
gotchas that are specific to this kind of IoT deployment.

If you only read one doc to understand the *communications* of this system,
read this one. For per-component internals see
[FIRMWARE.md](FIRMWARE.md) / [BACKEND.md](BACKEND.md) / [DASHBOARD.md](DASHBOARD.md).

---

## 1. Layered IoT architecture

This project is a textbook **edge → fog → cloud** pipeline, scaled down to
a lab. The "cloud" is a Docker stack on a laptop, but the role separation
is real.

```
              ┌───────────────────────────────────────────────────────────┐
  EDGE        │  ESP32 PRODUCER  — sensing + local decision (mist comp.)  │
  (devices)   │  ESP32 GATEWAY   — actuation (barrier LEDs)               │
              └───────────────────────────────────────────────────────────┘
                                   │  ESP-NOW (L2, no IP)
              ┌───────────────────────────────────────────────────────────┐
  FOG         │  ESP32 CONSUMER  — protocol bridge ESP-NOW ⇄ MQTT         │
  (gateway)   │  mqtt_bridge     — MQTT ⇄ HTTP, presence, handshake ACK   │
              └───────────────────────────────────────────────────────────┘
                                   │  MQTT (L7 / TCP) + HTTP (L7 / TCP)
              ┌───────────────────────────────────────────────────────────┐
  CLOUD       │  mosquitto · db_service · pipeline_service · web_service   │
  (services)  │  persistence, CV inference, dashboard, REST API           │
              └───────────────────────────────────────────────────────────┘
```

**Why this matters in IoT terms:** the *decision* (is the spot occupied?)
is taken at the extreme edge (the producer), not in the cloud. Only the
**result** (1 boolean) crosses the constrained ESP-NOW link. The raw signal
is sent separately over MQTT purely for observability. That is the defining
property of *mist / fog computing*: push computation outward, send
semantics not samples.

---

## 2. Protocol stack — OSI mapping

| This system's link            | Phys/MAC                | Network | Transport | Application      | Typical latency |
|-------------------------------|-------------------------|---------|-----------|------------------|-----------------|
| Producer ⇄ Consumer / Gateway | 802.11 (2.4 GHz) + ESP-NOW vendor action frames | none (no IP) | none (L2 ACK only) | `espnow_data_t` struct | < 5 ms |
| ESP32 ⇄ Broker                | 802.11                  | IPv4    | TCP       | MQTT 3.1.1       | 10–100 ms       |
| Container ⇄ Container         | Docker bridge (veth)    | IPv4    | TCP       | MQTT / HTTP      | < 1 ms          |
| Browser ⇄ web_service         | Ethernet/WiFi           | IPv4    | TCP       | HTTP/1.1         | 1–50 ms         |

Three application protocols, each chosen for a reason:

| Protocol | Where                       | Why this one                                                                 |
|----------|-----------------------------|------------------------------------------------------------------------------|
| **ESP-NOW** | Producer ↔ Consumer/Gateway | Connection-less, no AP association needed, ~ms latency, tiny payloads. Ideal for the "last metre" sensor→gateway hop. |
| **MQTT**    | ESP32s ↔ broker, services   | Pub/sub decouples producers from consumers; retained messages + LWT give cheap presence/state; QoS 1 gives at-least-once without TCP-app complexity. |
| **HTTP/REST** | Browser ↔ web, service ↔ service | Ubiquitous, debuggable with `curl`, trivial request/response semantics for the DB and CV calls. |

---

## 3. ESP-NOW (the edge link)

### 3.1 What it is

ESP-NOW is Espressif's connection-less protocol built on top of the 802.11
**vendor-specific action frame**. There is **no IP, no TCP, no association**
to an access point required for the data itself — though in this project the
ESP32s are *also* joined to the WiFi AP (for MQTT), and ESP-NOW piggybacks
on whatever channel that association is using.

### 3.2 Channel constraint (critical)

> ESP-NOW peers MUST be on the **same 2.4 GHz channel**.

Because all three ESP32s associate to the *same* AP (`WIFI_SSID`), they end
up on the same channel automatically — the AP dictates it. The configured
`ESPNOW_WIFI_CHANNEL` in `include/espnow_config.h` is informational; the
real channel is whatever the AP assigned at association time. On a
multi-AP network with the same SSID on different channels, two ESP32s can
land on different channels and ESP-NOW silently fails. Single home router
or phone hotspot → always same channel → fine.

### 3.3 Addressing

- 6-byte MAC addresses (the WiFi STA MAC of each board).
- Producer → Consumer is **unicast** to `CONSUMER_MAC_ADDR`
  (`include/user_config.h`). A wrong MAC = no delivery (see
  [TROUBLESHOOTING §8](TROUBLESHOOTING.md)).
- The consumer **learns** the producer's MAC from the first received frame
  (`recv_info->src_addr`) and registers it dynamically as a peer, so it can
  send the ACK back without a hardcoded producer MAC.

### 3.4 Frame payload

Defined in [`include/espnow_config.h`](../include/espnow_config.h):

```c
typedef struct {
    uint8_t  topic;            // 0=link, 1=sensor1, 2=sensor2, 99=stack ACK
    float    distance_cm;      // raw cm; -100 = "no object"
    uint32_t timestamp;        // producer seconds-since-boot
    bool     below_threshold;  // the mist-computing decision
} espnow_data_t;               // 12–16 B incl. padding (≪ 250 B ESP-NOW max)
```

| `topic` | Name                      | Direction          | Meaning                              |
|---------|---------------------------|--------------------|--------------------------------------|
| 0       | `ESPNOW_TOPIC_HANDSHAKE`  | producer→consumer  | L2 link probe before the stack test  |
| 1       | `ESPNOW_TOPIC_SENSOR1`    | producer→consumer  | Sensor-1 reading (test or real)      |
| 2       | `ESPNOW_TOPIC_SENSOR2`    | producer→consumer  | Sensor-2 reading                     |
| 99      | `ESPNOW_TOPIC_STACK_ACK`  | consumer→producer  | "Whole stack verified, send real data" |

### 3.5 ACK semantics — the big gotcha

`ESP_NOW_SEND_SUCCESS` means an **802.11 MAC-layer ACK** came back. That ACK
is generated by the receiver's *WiFi hardware*, **before any firmware runs**.
It proves the destination radio is powered, in range, on-channel, and the
MAC matched. It does **not** prove the receiver's ESP-NOW driver or callback
processed the payload.

Consequence: a healthy `✓ Datos enviados correctamente` on the producer is
compatible with the consumer receiving **nothing** at the application layer.
Diagnose reception from the *consumer's* serial, never the producer's.

### 3.6 Power-save trap (root cause of a real bug we hit)

ESP-IDF defaults WiFi to `WIFI_PS_MIN_MODEM`: the radio sleeps between AP
DTIM beacons. AP-buffered frames wake it; **peer-to-peer ESP-NOW frames do
not**. A mostly-idle node (the consumer) misses most frames while still
occasionally MAC-ACKing them. Fix, applied in
[`src/wifi.c`](../src/wifi.c):

```c
ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));   // radio always on
```

Trade-off: ~50 mA → ~120 mA at 3.3 V. Acceptable on USB; for battery you'd
re-enable PS and schedule receiver wakeups. Full write-up:
[TROUBLESHOOTING §16](TROUBLESHOOTING.md).

---

## 4. MQTT (the aggregation backbone)

### 4.1 Broker

Eclipse Mosquitto, container `mosquitto`, MQTT **3.1.1**.

```conf
listener 1883            # plain MQTT/TCP
allow_anonymous true     # no auth — LAN lab only
persistence false        # retained msgs in RAM only
log_dest stdout
listener 9001            # MQTT-over-WebSocket (reserved for future browser client)
protocol websockets
```

- **No TLS, no auth.** Acceptable because the whole thing lives on a private
  LAN/hotspot. For anything real: `password_file` + `listener 8883` with
  certs. See §8.
- **`persistence false`**: retained messages live only while the broker
  process lives. A broker restart wipes the retained handshake ACK and all
  `status/*` — which is exactly what `make dashboard-clean` exploits.

### 4.2 Topic inventory (complete)

| Topic                | Publisher → Subscriber(s)                        | Payload (JSON unless noted)                                              | QoS | Retain | LWT |
|----------------------|--------------------------------------------------|--------------------------------------------------------------------------|-----|--------|-----|
| `sensors/posicion1`  | producer → bridge                                | `{"value":<float cm>,"below_threshold":<bool>,"timestamp":<int>}`        | 1   | yes    | —   |
| `sensors/posicion2`  | producer → bridge                                | same shape                                                                | 1   | yes    | —   |
| `sensors/ack`        | bridge → consumer                                | `{"ready":true,"timestamp":"<ISO-8601>"}`                                | 1   | yes    | —   |
| `gateway/open`       | web_service → gateway                            | `{"action":"entry"\|"exit","plate":"…","space_id":"…","duration_ms":5000}`| 1   | no     | —   |
| `status/producer`    | producer → bridge                                | `{"online":true\|false}`                                                  | 1   | yes    | ✅  |
| `status/consumer`    | consumer → bridge                                | `{"online":true\|false}`                                                  | 1   | yes    | ✅  |
| `status/gateway`     | gateway → bridge                                 | `{"online":true\|false}`                                                  | 1   | yes    | ✅  |
| `status/bridge`      | bridge → (self / any watcher)                    | `{"online":true\|false,"ts":<ISO|null>}`                                  | 1   | yes    | ✅  |
| `status/web`         | web_service → (any watcher)                      | `{"online":true}` (boot only)                                            | 1   | yes    | —   |

Wildcards in use: bridge subscribes `sensors/#` and `status/+`; consumer
subscribes the exact `sensors/ack`; gateway subscribes the exact
`gateway/open`.

### 4.3 QoS — what we use and why

| QoS | Guarantee            | Used for                              | Rationale                                                       |
|-----|----------------------|---------------------------------------|-----------------------------------------------------------------|
| 0   | at most once         | (not used)                            | We never tolerate silent loss on the control paths.            |
| 1   | at least once        | **everything in this project**        | Survives a dropped TCP segment / brief reconnect. Duplicates are made harmless by idempotent handlers (e.g. `if (!ack_from_web)` on the consumer, "only on change" guard in the bridge). |
| 2   | exactly once         | (not used)                            | The 4-way handshake overhead isn't worth it; our consumers are already idempotent. |

### 4.4 Retain — why it's load-bearing here

A **retained** message is stored by the broker and delivered immediately to
any *future* subscriber. We use it as cheap distributed state:

- `sensors/ack` retained → a consumer that reboots after the handshake
  *immediately* re-learns "stack already verified" without waiting for
  another producer test cycle.
- `status/<role>` retained → the dashboard shows the last known liveness of
  every node the instant it loads, even for nodes that connected hours ago.
- `gateway/open` is **not** retained — a barrier "open" is a discrete event;
  replaying a stale one to a reconnecting gateway would be wrong.

### 4.5 Last Will & Testament (presence)

Every long-lived MQTT client registers an LWT before connecting:

```
will topic   = status/<role>
will payload = {"online":false}
will qos     = 1, will retain = 1
```

If the broker loses the client's TCP socket *ungracefully* (crash, power
loss, WiFi drop) it auto-publishes the will. Combined with the explicit
`{"online":true}` the client publishes on `MQTT_EVENT_CONNECTED`, this gives
a self-healing presence system with **zero polling**. `web_service` is the
only exception — it uses fire-and-forget `paho.publish.single()` so it can
only announce *online*, never *offline*.

Caveat: LWT only fires on a *broker-detected* disconnect (TCP RST or
keepalive timeout). A frozen device holding its socket open still looks
"online" until the keepalive (`keepalive = 120 s`) lapses — so worst-case
staleness is ~1.5 × keepalive ≈ 3 min. A TTL/heartbeat would tighten this
(listed in `to-do.md`).

### 4.6 Keepalive / reconnect

- ESP-IDF clients: `keepalive = 120 s`, `reconnect_timeout_ms = 5000`,
  `network.timeout_ms = 10000`. `refresh_connection_after_ms` is
  deliberately **unset** (a previous value of 60 000 forced a reconnect
  every minute and kept demoting the consumer FSM — see commit history).
- `paho` bridge: `keepalive = 60 s`, `loop_forever()` auto-reconnects.

---

## 5. HTTP / REST (services & browser)

All HTTP is plain HTTP/1.1, JSON bodies, no auth (same LAN-only assumption).

### 5.1 Endpoint inventory

| Method | Endpoint (on)                         | Caller            | Purpose                                            |
|--------|---------------------------------------|-------------------|----------------------------------------------------|
| GET    | `/` (web:8080)                        | browser           | dashboard HTML                                     |
| GET    | `/api/status` (web)                   | browser poll 2 s  | proxies `db:/stats`                                |
| GET    | `/api/spaces` (web)                   | browser poll 3 s  | proxies `db:/spaces`                               |
| GET    | `/api/plates/active` (web)            | browser poll 4 s  | proxies `db:/plates/active`                        |
| GET    | `/api/plates/history` (web)           | browser poll 8 s  | proxies `db:/plates/history`                       |
| GET    | `/api/sensors` (web)                  | browser poll 2 s  | proxies `mqtt_bridge:/data`                        |
| POST   | `/api/scan` (web)                     | browser           | image → `pipeline:/scan` → `db:/plates`            |
| POST   | `/api/plates/<id>/exit` (web)         | browser           | → `db:/plates/<id>/exit`, then publishes `gateway/open` |
| POST   | `/scan` (pipeline:5000)               | web_service       | YOLO+EasyOCR inference, returns plates             |
| GET    | `/health` (pipeline)                  | (manual)          | liveness                                           |
| GET/POST | `/spaces`, `/spaces/<id>` (db:5001) | web, bridge       | sensor-driven occupancy + queries                  |
| POST   | `/plates`, `/plates/<id>/exit` (db)   | web               | camera-driven visit lifecycle                      |
| GET    | `/stats`, `/plates/*` (db)            | web               | dashboard data                                     |
| GET    | `/data`, `/health` (bridge:5002)      | web               | live sensor feed + component presence              |

### 5.2 The two write paths into the DB (authority split)

- `space_state` (tile colour) ← **sensor only**, via
  `bridge → POST db:/spaces/<id>`.
- `active_visits` (plate↔spot) ← **camera only**, via
  `web → POST db:/plates`.

They are deliberately decoupled; divergence is a feature (it surfaces
sensor-vs-camera disagreement). Full rationale in
[ARCHITECTURE.md](ARCHITECTURE.md#authority-split).

---

## 6. Complete port inventory

| Port | Bound by         | Protocol     | Host-exposed? | Reachable from        | Purpose                                  |
|------|------------------|--------------|---------------|-----------------------|------------------------------------------|
| 1883 | mosquitto        | TCP / MQTT   | **yes** `0.0.0.0:1883` | ESP32s, LAN, containers | Primary MQTT bus                         |
| 9001 | mosquitto        | TCP / WS     | yes           | LAN browsers          | MQTT-over-WebSocket (reserved/future)    |
| 5000 | pipeline_service | TCP / HTTP   | yes (debug)   | LAN, containers       | `POST /scan`, `GET /health`              |
| 5001 | db_service       | TCP / HTTP   | yes (debug)   | LAN, containers       | DB REST API                              |
| 5002 | mqtt_bridge      | TCP / HTTP   | **no**        | containers only       | `/data`, `/health` (consumed by web)     |
| 8080 | web_service      | TCP / HTTP   | **yes** `0.0.0.0:8080` | LAN browsers          | Dashboard + `/api/*`                     |
| —    | ESP-NOW          | 802.11 L2    | n/a           | on-channel ESP32s     | Edge sensor/actuator link (no IP/port)   |

Notes:

- Only **1883** and **8080** *need* host exposure for normal operation.
  5000/5001 are exposed for debugging convenience; 5002 is internal only.
- The Docker Compose bridge network gives every container a DNS name equal
  to its service name (`mosquitto`, `db`, `pipeline`, `mqtt_bridge`,
  `web`). Inter-service URLs use those names, never IPs.
- Host firewall must allow inbound **1883/tcp** (ESP32s) and **8080/tcp**
  (browsers). See [TROUBLESHOOTING §11](TROUBLESHOOTING.md).

---

## 7. Network topology & addressing

```
                    Wi-Fi AP (router / phone hotspot, 2.4 GHz, one channel)
                     │            │            │            │
        ┌────────────┘   ┌────────┘   ┌────────┘   ┌────────┘
   ┌────┴─────┐    ┌──────┴────┐  ┌────┴─────┐  ┌───┴──────────────┐
   │ PRODUCER │    │ CONSUMER  │  │ GATEWAY  │  │  Docker host PC  │
   │ STA + ENW│≈≈≈≈│ STA + ENW │  │ STA only │  │  (DOCKER_HOST_IP)│
   └──────────┘ENW └─────┬─────┘  └────┬─────┘  └───────┬──────────┘
        ENW = ESP-NOW    │ MQowQTT     │ MQTT           │ docker0 bridge
        (L2, on-channel) └─────────────┴────────────────┤  172.x.x.x/16
                                                         │  (mosquitto, db,
                                                         │   pipeline, bridge,
                                                         │   web)
                              browser ──HTTP:8080────────┘
```

- **All ESP32s + the PC must share the same L2 network** (same AP). The
  ESP32s reach the broker at `DOCKER_HOST_IP:1883` — that IP is the PC's
  address *on the WiFi the ESP32s are on*, not a Docker-internal IP.
- `DOCKER_HOST_IP` is compiled into the firmware
  (`include/user_config.h`) → change network ⇒ re-flash.
  This is the #1 recurring failure ([TROUBLESHOOTING §1–§3](TROUBLESHOOTING.md)).
- iPhone Personal Hotspot uses `172.20.10.0/28` **and isolates clients** —
  ESP-NOW (L2) still works, but ESP32↔broker (needs L3 client-to-client)
  does not. Use a real router or Android hotspot.

---

## 8. End-to-end message timelines

### 8.1 Boot / stack handshake (cold start)

```
t   PRODUCER                 CONSUMER                BRIDGE / BROKER         DASHBOARD
0   wifi up, PS=NONE         wifi up, PS=NONE        (containers up)
1   S_ESPNOW_HANDSHAKE
    └ENW topic=0 ───────────►learn producer MAC
                              🤝 link OK
2   S_STACK_HANDSHAKE
    └ENW (1,6.0)(2,7.0)──────►(forwarded? no — bridge sees MQTT path)
    └MQTT sensors/posicion1=6 ─────────────────────► bridge: seen_s1
    └MQTT sensors/posicion2=7 ─────────────────────► bridge: seen_s2
3                                                    bridge pub sensors/ack(retain)
4                             MQTT sensors/ack ◄──── (broker)              banner→"ok"
                              ✅ verified
                              └ENW topic=99 ────────►(to producer)
5   📨 ACK rx
    S_RUNNING (sensors init)
6   loop: read→decide→ENW + MQTT every SENSOR_PERIOD_MS
```

### 8.2 Car entry (camera path) + barrier

```
browser ──POST /api/scan(img,space)──► web
web ──POST pipeline:/scan(img)──────► pipeline (YOLO+OCR) ──plates──► web
web ──POST db:/plates{plate,space}──► db (active_visits insert)
web ──MQTT pub gateway/open{entry}──► broker ──► gateway
gateway: queue → pulse ENTRY LED (GPIO25) for duration_ms
                                  (space_state colour still sensor-driven,
                                   independent of this path)
```

### 8.3 Car exit

```
browser ──POST /api/plates/<id>/exit──► web
web ──POST db:/plates/<id>/exit──────► db (move active→plate_events)
web ──MQTT pub gateway/open{exit}────► broker ──► gateway
gateway: pulse EXIT LED (GPIO26)
```

### 8.4 Real occupancy update (steady state)

```
producer: HC-SR04 read → distance < PARKING_THRESHOLD_CM ?
          └ LED set, ENW frame, MQTT sensors/posicionN{value,below_threshold}
bridge:   on change → POST db:/spaces/<id>{occupied}
db:       space_state updated + space_events row (source='sensor')
browser:  /api/spaces poll (3 s) → tile turns red/green
```

---

## 9. Timing & reliability budget

| Path                          | Nominal period / latency        | Bound by                                  |
|-------------------------------|----------------------------------|-------------------------------------------|
| Sensor read→ENW→MQTT          | `SENSOR_PERIOD_MS` (2000 ms)     | producer loop (`vTaskDelayUntil`)         |
| ENW one-way                   | < 5 ms                           | 802.11 action frame                       |
| MQTT publish→bridge           | 10–100 ms                        | WiFi + TCP + broker                       |
| bridge→db POST                | < 5 ms                           | Docker bridge net                         |
| Dashboard tile refresh        | ≤ 3 s                            | `/api/spaces` poll interval               |
| Dashboard sensor card refresh | ≤ 2 s (= `DASHBOARD_REFRESH_MS`) | `/api/sensors` poll interval              |
| Presence going stale          | ≤ ~3 min worst case              | MQTT keepalive (120 s) × 1.5              |
| Stack-handshake convergence   | a few × `SENSOR_PERIOD_MS`       | producer keeps retrying until ACK         |

Reliability mechanisms in play:

- **At-least-once** everywhere (MQTT QoS 1) + **idempotent** receivers.
- **Hysteresis** on the sensor (3 consecutive failures before declaring
  `-100` "no object") absorbs spurious HC-SR04 echo timeouts.
- **Retained state** (`sensors/ack`, `status/*`) makes reconnects cheap.
- **FSM gating**: producer won't emit real data until the *whole stack*
  is verified; consumer FSM is *sticky* in `RUNNING` so MQTT churn doesn't
  reset it.
- **Power-save disabled** so the edge link doesn't silently drop frames.

---

## 10. Security posture (and how to harden)

This is a **lab build on a trusted private network**. Explicit
non-goals → real deployment fixes:

| Aspect            | Now (lab)                    | Production hardening                                   |
|-------------------|------------------------------|--------------------------------------------------------|
| MQTT auth         | `allow_anonymous true`       | `password_file` or per-device client certs            |
| MQTT transport    | plaintext `:1883`            | TLS `:8883`, broker + client certs, `require_certificate` |
| ESP-NOW           | unencrypted                  | `esp_now_set_pmk()` + per-peer LMK (AES-128-CCM)      |
| HTTP APIs         | no auth, plaintext           | reverse proxy w/ TLS + token/Basic auth                |
| Secrets           | WiFi creds in `user_config.h`| NVS-encrypted provisioning / BLE provisioning          |
| Network exposure  | ports on `0.0.0.0`           | bind to LAN iface only / firewall allowlist            |
| Plate data        | stored cleartext SQLite      | at-rest encryption, retention policy (GDPR: plates are PII) |

None of these are wired up because the assignment scope is the IoT data
path, not infosec — but they're the obvious next steps and worth stating.

---

## 11. Quick cross-reference

| You want to know…                          | Go to                                            |
|--------------------------------------------|--------------------------------------------------|
| Why a protocol/port was chosen             | this doc, §2–§6                                   |
| The FSM diagrams                           | [ARCHITECTURE.md](ARCHITECTURE.md)                |
| ESP32 pinout / build flags / flashing      | [FIRMWARE.md](FIRMWARE.md)                        |
| A Docker service's internals/env vars      | [BACKEND.md](BACKEND.md)                          |
| Dashboard layout / polling                 | [DASHBOARD.md](DASHBOARD.md)                      |
| "It doesn't work"                          | [TROUBLESHOOTING.md](TROUBLESHOOTING.md)          |
