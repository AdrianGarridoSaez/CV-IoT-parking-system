# IoT Smart Parking 

![Sumarary of the project](media/summary.png)

End-to-end IoT system that demonstrates the full edge-to-cloud pipeline used
in modern smart-parking deployments. **Three ESP32 boards** measure
parking-space occupancy with ultrasonic sensors and take the decision at the
extreme edge (*mist computing*), relay only the boolean result over ESP-NOW,
bridge it to MQTT, persist it in a SQLite database, and surface it in a live
web dashboard alongside a YOLO/EasyOCR license-plate scanner and a simulated
entry/exit barrier.

Highlights:

- **Bidirectional stack handshake** — no real data is published until the
  whole chain (ESP-NOW → MQTT → bridge → DB → web) has been verified
  end-to-end with fixed test values.
- **Component presence** — every MQTT participant publishes a retained
  `status/<role>` topic with an MQTT Last Will; the dashboard shows a live
  online/offline badge per node.
- **Sensor/camera authority split** — tile colour is sensor-driven,
  plate↔spot binding is camera-driven; their divergence is a visible signal,
  not a bug.

---

## In one diagram

```
  ┌─────────────────┐      ┌─────────────────┐      ┌─────────────────┐
  │ ESP32 PRODUCER  │      │ ESP32 CONSUMER  │      │ ESP32 GATEWAY   │
  │ 2× HC-SR04      │ ESP- │ ESP-NOW ⇄ MQTT  │      │ 2× LED          │
  │ 4× LED          │ NOW  │ "boolean sink"  │      │ MQTT subscriber │
  │ + WiFi/MQTT     │═════▶│ + WiFi/MQTT     │      │ (barrier sim)   │
  └────────┬────────┘  ◀── └────────┬────────┘      └────────┬────────┘
           │ MQTT (raw cm)          │ MQTT (ACK)             │ MQTT (gateway/open)
           ▼                        ▼                        ▼
  ┌──────────────────────────────────────────────────────────────────────┐
  │ Docker host  ─────────────────────────────────────────────────────── │
  │                                                                      │
  │  ┌────────────┐ MQTT  ┌──────────────┐  HTTP  ┌──────────────────┐   │
  │  │ Mosquitto  │◀────▶│ mqtt_bridge   │◀──────▶│ db_service       │   │
  │  │  :1883     │       │ stack-h. ACK │        │ Flask + SQLite   │   │
  │  └────────────┘       │ sensor → DB  │        │  :5001           │   │
  │     ▲                 │  :5002       │        └──────────────────┘   │
  │     │ MQTT pub        └──────┬───────┘                ▲              │
  │     │ (gateway/open)         │                        │ HTTP         │
  │     │                        ▼                        │              │
  │  ┌──┴───────────────┐    ┌──────────────────┐ ┌──────┴─────────┐     │
  │  │ web_service      │───▶│ pipeline_service │ │ ↑ scan + exit  │     │
  │  │ dashboard :8080  │    │ YOLO + EasyOCR   │ │   POSTs        │     │
  │  │ /api/* proxies   │    │  :5000           │ └────────────────┘     │
  │  └──────────────────┘    └──────────────────┘                        │
  │      ▲                                                               │
  │      │ HTTP                                                          │
  │   browser                                                            │
  └──────────────────────────────────────────────────────────────────────┘
```

## Quick start

You need:

- A Linux/macOS/Windows host with Docker installed.
- **Three ESP32 dev boards**:
  - *Producer* — wired to 2× HC-SR04 sensors and 4× LEDs.
  - *Consumer* — gateway between ESP-NOW and MQTT (no peripherals).
  - *Gateway* — simulates the parking barrier with 2× LEDs (entry + exit).
- PlatformIO Core (`pip install platformio`).
- All three ESP32s and the host on the **same WiFi network**.

Then:

```bash
# 1. Edit credentials & host IP in include/user_config.h
#    (WIFI_SSID, WIFI_PASS, DOCKER_HOST_IP, CONSUMER_MAC_ADDR)

# 2. Flash all three ESP32s
make build               # compile all three firmwares
make upload-consumer     # flash + open serial monitor (/dev/ttyUSB1)
                         # → copy its MAC into CONSUMER_MAC_ADDR
make upload-producer     # /dev/ttyUSB0
make upload-gateway      # /dev/ttyUSB2

# 3. Bring up the Docker backend
make stack-rebuild       # build all images and start (first time)
make ps                  # verify all 5 containers are Up
make url                 # prints the dashboard URL

# 4. Open the dashboard in a browser
#    http://<your-LAN-IP>:8080
```

Run `make help` to see every available target with brief descriptions.

## Repository layout

```
labo/final/
├── README.md                         ← you are here
├── Makefile                          ← single source of truth for every dev command
├── platformio.ini                    ← 3 PIO environments (producer / consumer / gateway)
├── to-do.md                          ← open items & ideas
├── .gitattributes / .gitignore
│
├── include/                          ← public C headers shared by src/
│   ├── user_config.h                 ← Wi-Fi, broker IP, MAC, threshold, period
│   ├── espnow_config.h               ← ESP-NOW topic IDs and frame struct
│   ├── mqtt_config.h                 ← MQTT broker URI and topic strings
│   ├── gpio_config.h                 ← HC-SR04 + LED pin defines
│   ├── gateway.h                     ← gateway-role entry point
│   ├── ultrasonic.h                  ← HC-SR04 driver header
│   └── consumer.h / producer.h / wifi.h / chip_info.h / nvs_config.h / mqtt.h
│
├── src/                              ← ESP32 firmware
│   ├── main.c                        ← role dispatcher (-DIS_PRODUCTOR / -DIS_CONSUMER / -DIS_GATEWAY)
│   ├── producer_sensors.c            ← producer FSM + sensor loop + LEDs + MQTT
│   ├── consumer_sensors.c            ← consumer FSM + ESP-NOW recv + MQTT sub
│   ├── gateway_task.c                ← gateway: MQTT sub + ENTRY/EXIT LED pulse
│   ├── espnow_config.c               ← bidirectional ESP-NOW transport
│   ├── ultrasonic.c / gpio_config.c
│   └── wifi.c / nvs_config.c / chip_info.c
│
├── services/                         ← Docker backend (the "cloud" side)
│   ├── docker-compose.yaml           ← 5 services: broker, bridge, db, pipeline, web
│   ├── mosquitto/config/             ← broker config
│   ├── mqtt_bridge/                  ← MQTT → DB + stack-handshake ACK + presence + sensor history
│   ├── db_service/                   ← Flask + SQLite (space_state, plates, events)
│   ├── pipeline_service/             ← YOLO + EasyOCR plate-recognition worker
│   └── web_service/                  ← Flask dashboard (HTML + /api proxies)
│
├── plate_cv/                         ← CV training scripts, dataset, weights
│
├── docs/                             ← detailed documentation (English)
│   ├── README.md                     ← doc index — start here
│   ├── ARCHITECTURE.md               ← data flow, FSM diagrams, authority split
│   ├── PROTOCOLS.md                  ← IoT reference: protocols, ports, QoS, topology
│   ├── FIRMWARE.md                   ← ESP32 details (3 roles)
│   ├── BACKEND.md                    ← every Docker service in detail
│   ├── DASHBOARD.md                  ← the UI and its endpoints
│   └── TROUBLESHOOTING.md            ← common bugs and fixes
│
├── memoria/                          ← LaTeX report in Spanish (compiles to main.pdf)
│
└── legacy/                           ← retired code kept for reference (not used)
```

## Where to read next

| If you want to…                                       | Read                                       |
|-------------------------------------------------------|--------------------------------------------|
| Understand the full system, data flow, FSMs           | [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) |
| Dig into protocols, ports, QoS, addressing, timing   | [`docs/PROTOCOLS.md`](docs/PROTOCOLS.md) — the IoT reference |
| Modify or debug the ESP32 firmware                    | [`docs/FIRMWARE.md`](docs/FIRMWARE.md)     |
| Add a Docker service or change DB/bridge logic        | [`docs/BACKEND.md`](docs/BACKEND.md)       |
| Touch the dashboard HTML/JS or the web API            | [`docs/DASHBOARD.md`](docs/DASHBOARD.md)   |
| Diagnose why something isn't working                  | [`docs/TROUBLESHOOTING.md`](docs/TROUBLESHOOTING.md) |

## Credits

- ESP32 ESP-IDF + PlatformIO
- Eclipse Mosquitto
- Flask + SQLite
- Ultralytics YOLO + EasyOCR
- Chart.js
# CV-IoT-parking-system
