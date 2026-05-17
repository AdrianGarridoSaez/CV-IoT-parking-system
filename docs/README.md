# Documentation

Six focused docs, in increasing depth. Read them top-down on a first pass;
treat them as reference afterwards.

| Doc                                          | What's in it                                                                 |
|----------------------------------------------|------------------------------------------------------------------------------|
| [ARCHITECTURE.md](ARCHITECTURE.md)           | The big picture — data flow, FSMs, authority split, configuration. **Start here.** |
| [PROTOCOLS.md](PROTOCOLS.md)                  | **The IoT reference**: OSI mapping, ESP-NOW/MQTT/HTTP internals, QoS/retain/LWT, the complete port inventory, network topology, message timelines, timing budget, security posture. |
| [FIRMWARE.md](FIRMWARE.md)                   | All three ESP32 roles (producer / consumer / gateway): pinout, ESP-NOW frame, FSMs, sensor read logic, LED control, MQTT publish. |
| [BACKEND.md](BACKEND.md)                     | All five Docker services (Mosquitto, mqtt_bridge, db_service, pipeline_service, web_service): config, endpoints, internals. |
| [DASHBOARD.md](DASHBOARD.md)                 | The web UI: layout, polling cycle, CSS state classes, how to tweak it.       |
| [TROUBLESHOOTING.md](TROUBLESHOOTING.md)     | Common failure modes with symptoms, root causes, checks, and one-line fixes. |

> If your interest is specifically the **communications / networking** side
> (protocols, ports, QoS, addressing) jump straight to
> [PROTOCOLS.md](PROTOCOLS.md) — it's the consolidated IoT reference.

## Quick reference — what controls what

| Concern                                | Configured in                                            |
|----------------------------------------|----------------------------------------------------------|
| Wi-Fi SSID / password                  | [`include/user_config.h`](../include/user_config.h)      |
| Docker host IP for MQTT                | [`include/user_config.h`](../include/user_config.h)      |
| Consumer's MAC for ESP-NOW             | [`include/user_config.h`](../include/user_config.h)      |
| Occupancy threshold (cm)               | [`include/user_config.h`](../include/user_config.h) — `PARKING_THRESHOLD_CM` |
| Sensor period & dashboard refresh      | [`include/user_config.h`](../include/user_config.h) — `SENSOR_PERIOD_MS` & matching JS constant |
| Gateway barrier default pulse          | [`include/user_config.h`](../include/user_config.h) — `GATE_OPEN_DURATION_MS` |
| Pin assignments (HC-SR04 + LEDs)       | [`include/gpio_config.h`](../include/gpio_config.h)      |
| Parking-space ↔ sensor mapping         | [`services/docker-compose.yaml`](../services/docker-compose.yaml) (env vars on `mqtt_bridge`) |
| Number / IDs of parking spots          | [`services/docker-compose.yaml`](../services/docker-compose.yaml) (env var on `db`) |
| Gateway MQTT topic + duration override | [`services/docker-compose.yaml`](../services/docker-compose.yaml) (env vars on `web`) |

## Top common mistakes

(Full list with diagnostics in [TROUBLESHOOTING.md](TROUBLESHOOTING.md).)

1. **ESP32 and PC on different WiFi networks** → the broker IP is unreachable.
2. **iPhone Personal Hotspot isolates clients** → same SSID, but devices can't see each other.
3. **Forgot to re-flash after editing `user_config.h`** → old IP/MAC still baked into the binary.
4. **Forgot to rebuild Docker images after editing Python/HTML** → `make up` reuses old images. Use `make stack-rebuild`.
5. **HC-SR04 wiring**: TRIG/ECHO swapped, 3.3 V instead of 5 V on `VCC`, no voltage divider on `ECHO`.
6. **Wrong build environment** — boards flashed with the wrong role (`-DIS_PRODUCTOR` / `-DIS_CONSUMER` / `-DIS_GATEWAY`).
7. **Stale `CONSUMER_MAC_ADDR`** — typo (`84` decimal vs. `0x84` hex), or copied the wrong board's MAC.
8. **Gateway LED stuck on** — old code used GPIO 2 (strapping pin + on-board LED). Current firmware uses GPIO 25 (ENTRY) / GPIO 26 (EXIT).
