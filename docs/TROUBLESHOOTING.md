# Troubleshooting & common mistakes

Failure modes ordered from "almost everyone hits this once" to "rare gotcha".
Each one has a **symptom**, **why** it happens, a one-command **check**, and a
**fix**.

A flowchart for narrowing down the symptom is at the bottom.

---

## 1. ESP32 and PC on different WiFi networks

**Symptom.** Consumer logs `transport_base: Failed to open a new connection`
with errno `32772` or `32774`, on a loop.

**Why.** `DOCKER_HOST_IP` is your PC's IP **on a specific network**. If the
ESP32 is on a different SSID, the broker IP is unreachable.

**Check.**
```bash
ip -4 addr | grep inet           # your PC's IPs (Linux/macOS)
# On the ESP32 boot log, look for: "IP obtenida: x.x.x.x"
```
Both must share the same `/24` (or whatever the subnet is).

**Fix.** Connect both to the same WiFi. Update `WIFI_SSID`, `WIFI_PASS`,
`DOCKER_HOST_IP` in [`include/user_config.h`](../include/user_config.h),
then re-flash both ESP32s.

---

## 2. iPhone Personal Hotspot — client isolation

**Symptom.** Same as #1 (TCP connect fails), but the ESP32 *is* on the same
SSID as your laptop.

**Why.** iPhone Personal Hotspot uses subnet `172.20.10.0/28` and **isolates
clients from each other** for security. Both devices have internet, but
they cannot see each other on the LAN.

**Check.** From the PC, `ping <ESP32-IP>` times out.

**Fix.** Use any non-iPhone access point — a regular router, Android
hotspot, or macOS Internet Sharing. None of those isolate by default.

---

## 3. ESP32 firmware not re-flashed after editing `user_config.h`

**Symptom.** Logs show the **old** broker URI, MAC, or threshold even after
`make stack-rebuild`.

**Why.** `make stack-rebuild` only touches Docker. The ESP32 binary lives on
the board's flash and only changes when you `make upload-*`.

**Check.** Compare the URI in the consumer's boot banner against the value
in `include/user_config.h` *right now*.

**Fix.**
```bash
make upload-consumer
make upload-producer
```

---

## 4. Docker image not rebuilt after editing Python/HTML

**Symptom.** A change you made in `app.py` or `index.html` isn't visible.
Cards still show old values; new endpoints return 404.

**Why.** `make up` reuses existing images. Python and HTML files are
**baked into the image** at build time via `COPY app.py .` — they're not
live-mounted (except `plate_cv/`).

**Fix.**
```bash
make stack-rebuild        # full rebuild + restart
# or, just one service:
docker compose -f services/docker-compose.yaml up -d --build <service>
```

---

## 5. HC-SR04 wiring

| Wrong                                  | Symptom                                              | Fix                                                  |
|----------------------------------------|------------------------------------------------------|------------------------------------------------------|
| TRIG and ECHO swapped                  | `PING_TIMEOUT` errors, eventually publishes `-100`   | Swap the pins. TRIG = output, ECHO = input.          |
| `VCC` on 3.3 V rail                    | Works at very short range, otherwise flaky          | Move `VCC` to the board's `VIN`/`5V` pin.            |
| `ECHO` direct to ESP32 (5 V into 3.3 V) | Slow GPIO drift; chip damage over time              | Add a 1 kΩ + 2 kΩ voltage divider on `ECHO`.         |
| Both sensors triggered simultaneously  | Acoustic crosstalk; random readings                  | Already mitigated in firmware (`SENSOR_PERIOD_MS/2` gap between reads). |

Default pin assignments are in [`include/gpio_config.h`](../include/gpio_config.h):

| Signal           | GPIO |
|------------------|------|
| Sensor 1 TRIG    | 19   |
| Sensor 1 ECHO    | 21   |
| Sensor 2 TRIG    | 22   |
| Sensor 2 ECHO    | 23   |
| LED S1 OCCUPIED  | 25   |
| LED S1 FREE      | 26   |
| LED S2 OCCUPIED  | 27   |
| LED S2 FREE      | 33   |

---

## 6. LED wiring mistakes

| Wrong                                    | Symptom                          | Fix                                                       |
|------------------------------------------|----------------------------------|-----------------------------------------------------------|
| LED reversed (cathode → GPIO)            | LED never lights                 | Flip it — long leg (anode) → resistor → GPIO.             |
| No series resistor                       | Briefly bright then dim/blown    | Add ~220 Ω.                                               |
| LED powered from 5 V                     | Risk of back-feeding the GPIO    | Anode side at 3.3 V (the GPIO sources 3.3 V when HIGH).   |
| Connected to GPIO 6–11                   | Board fails to boot              | Those pins are reserved for the SPI flash. Never use.     |
| Connected to GPIO 34–39                  | LED never lights                 | Those are input-only pins. Use 25–27, 32, 33.             |

The ESP32 sources roughly 6 mA at 220 Ω — bright enough to read across a
breadboard, well within the safe 12 mA-per-pin recommendation.

---

## 7. Wrong build environment for the role

**Symptom.** "Sensors do nothing" or "consumer is trying to read pins".

**Why.** Both boards flashed with the same role (both `esp32_productor` or
both `esp32_consumidor`).

**Check.** The serial banner on each board prints its role.

**Fix.**
```bash
make upload-producer    # board with sensors
make upload-consumer    # gateway board
```

---

## 8. Stale or typo'd `CONSUMER_MAC_ADDR`

**Symptom.** Producer logs `Error al enviar datos` repeatedly. The handshake
retry loop keeps trying forever.

**Common typo.**
```c
#define CONSUMER_MAC_ADDR {0x88, 0x57, 0x21, 0x94, 0x6E, 84}
//                                                       ^^
//                                          decimal 84 ≠ 0x84
```
Without the `0x`, the C compiler reads `84` as decimal (= `0x54`).

**Check.** Flash the consumer, read `MAC STA de este dispositivo
(CONSUMIDOR): XX:XX:XX:XX:XX:XX` from its serial. Compare against
`CONSUMER_MAC_ADDR`.

**Fix.** Paste that MAC byte-for-byte into `user_config.h` (every byte
prefixed with `0x`) and re-flash the **producer**.

---

## 9. Mosquitto silent crash (legacy)

**Symptom.** `make ps` shows `mosquitto` keeps restarting; `make logs-broker`
is empty except for the start banner.

**Why (historic).** Earlier versions of the compose file mounted
`mosquitto/data` and `mosquitto/log` from the host. Docker auto-creates
those as root-owned, and the `mosquitto` user (UID 1883) inside the
container can't write to them. The current compose only mounts the config
dir, so this should no longer happen.

**Fix.** Don't re-add data/log mounts unless you also pre-create the host
directories with the right ownership.

---

## 10. Stale dashboard data

**Symptom.** Dashboard shows values that don't match what the producer is
publishing right now (e.g. still showing the test values 6/7 long after
real readings should be flowing).

**Why.** `data.json` in the old subscriber survived across restarts, OR the
retained `sensors/ack` is keeping the pipeline state "ok" from a previous
session.

**Fix.**
```bash
make dashboard-clean      # wipes DB, retained ACK, and bridge memory
# or, full nuke:
make clean-data && make stack-rebuild
```

---

## 11. Firewall blocks port 1883

**Symptom.** `mosquitto_sub` from the host works (loopback), but the ESP32
fails to connect to `<host_LAN_IP>:1883`.

**Check (Linux).**
```bash
sudo ufw status
```

**Fix.**
```bash
sudo ufw allow 1883/tcp
```

On Windows or macOS, check the system firewall settings for an inbound rule
on TCP/1883.

---

## 12. Dashboard times are off by N hours

**Symptom.** All timestamps shown N hours behind/ahead of your wall clock.

**Why (already fixed in this codebase, but useful to know).** The DB stores
UTC. The browser is supposed to convert to local time via `new Date(iso)`,
but only works if the ISO string includes the timezone offset (`+00:00` at
the end). If you change the DB to store naive local time, the JS will
interpret it as UTC and shift it.

**Fix.** Keep the backend storing UTC ISO-8601 with offset. Don't strip
the offset client-side. For the bridge's chart labels, set `TZ` on the
container:
```yaml
mqtt_bridge:
  environment:
    - TZ=Europe/Madrid
```

---

## 13. Gateway ESP32 LED is always on (or never turns off)

**Symptom.** As soon as the gateway boots, its LED stays solid.

**Why.** Earlier revisions of the gateway used `GPIO_NUM_2` for the LED.
GPIO 2 is one of the ESP32's **strapping pins** AND is wired to the
on-board LED on most DevKit boards (sometimes through an inverter). The
boot ROM may drive it HIGH briefly, and on inverted boards "off in code"
shows as "on in hardware".

**Fix (already applied in the current codebase).** The gateway now uses
**GPIO 25 (ENTRY)** and **GPIO 26 (EXIT)** instead, with plain active-high
external LEDs (220 Ω → LED → GND). If you still see weirdness, double-check
your wiring matches the table in [FIRMWARE.md](FIRMWARE.md#gateway-board).

---

## 14. Gateway can't connect to MQTT (`Failed to open a new connection: 32772`)

**Symptom.** Gateway serial loops:
```
E (xxx) transport_base: Failed to open a new connection: 32772
E (xxx) GATEWAY: MQTT error
⚠️  MQTT desconectado (el cliente reintentará)
```

**Why.** Same root cause as §1/§2/§11 but on the gateway board: the
gateway's `DOCKER_HOST_IP` baked into the firmware is unreachable.

**Check.**
```bash
make monitor-gateway       # confirm the broker URI it's trying
ip -4 addr | grep inet     # current PC IP
```
The IP printed in the gateway boot banner (`Broker: mqtt://x.x.x.x:1883`)
must match a reachable interface from the same WiFi network the gateway is on.

**Fix.** Same recipe as the consumer:

1. Update `DOCKER_HOST_IP` in [`include/user_config.h`](../include/user_config.h).
2. `make upload-gateway` (the firmware needs the new IP baked in).
3. Confirm `make ps` shows `mosquitto-broker` Up and `make logs-broker` shows
   the gateway's new connection.

---

## 15. Garbled characters at gateway boot

**Symptom.** First few hundred bytes from the gateway are gibberish, then
the banner appears normally.

**Why.** Not a bug. The ESP32's first-stage ROM bootloader prints at a
fixed baud (typically 115200 but raw, no protocol). PlatformIO's monitor
opens the port at `monitor_speed = 115200` immediately, so for ~100 ms it
catches noise + ROM messages before user code starts.

**Fix.** Wait for the banner. If it bothers you, add
`monitor_filters = esp32_exception_decoder, time` and a `monitor_filters =
direct` in `platformio.ini`, or simply press the EN/RESET button after
attaching the monitor.

---

## 16. ESP-NOW: producer sees `✓ Datos enviados correctamente` but the consumer never receives anything

**Symptom.** Producer log shows a healthy mix of `✓ Datos enviados
correctamente` and `✗ Error al enviar datos` for the handshake test.
Consumer log shows it connected to WiFi + MQTT, even received `sensors/ack`,
but **never** printed `📌 MAC del productor aprendida` or any
`Datos recibidos de tamaño incorrecto` error.

**Why.** WiFi power-save. ESP-IDF defaults to `WIFI_PS_MIN_MODEM`, which
puts the radio to sleep between AP DTIM beacons. Peer-to-peer ESP-NOW
frames don't wake the radio the way AP-buffered frames do. The board can
still briefly come up to MAC-ACK an arriving unicast frame (which is why
the producer sees occasional `✓`), but the ESP-NOW driver upstack often
doesn't see it — the upper layers were asleep when the radio caught the
frame.

A board that *sends* a lot (the producer) keeps its radio alive by virtue
of being busy. A board that's mostly idle (the consumer) is the worst
case.

**Fix.** Disable power save right after `esp_wifi_start()` in
[`src/wifi.c`](../src/wifi.c):

```c
ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
```

This is already applied. If you ever fork `wifi.c`, keep that call —
without it, ESP-NOW reception is **silently** unreliable on idle nodes.

The cost is higher current draw (~50 mA → ~120 mA at 3.3 V on a DevKit),
which is fine on USB power. For battery-operated builds you'd want
`WIFI_PS_MIN_MODEM` back and a different strategy (e.g., scheduled wakes
on the receiver).

## 17. Pipeline service container takes forever to build

**Symptom.** `make stack-rebuild` hangs for several minutes on the first
run, specifically downloading YOLO weights and torch.

**Why.** That image is ~1 GB. First build is slow; subsequent rebuilds are
fast thanks to Docker layer caching.

**Fix.** Just wait. Or build only what changed:
```bash
docker compose -f services/docker-compose.yaml up -d --build web mqtt_bridge db
```
to skip the pipeline service.

---

## Quick triage flowchart

```
ESP32 connects to broker?
   ├─ NO  → §1 (different networks), §2 (hotspot isolation),
   │        §11 (firewall), §14 (gateway-specific)
   ├─ partial/flapping → §3 (old firmware), §9 (broker crash)
   └─ YES
         │
         Dashboard shows test values 6 and 7?
            ├─ NO  → §4 (image not rebuilt), §10 (stale state)
            └─ YES
                  │
                  Pipeline banner turns green?
                     ├─ NO  → §8 (bad MAC — consumer can't send ACK back)
                     │       §16 (WiFi power-save eating ESP-NOW frames on the consumer)
                     └─ YES
                           │
                           Real measurements show up?
                              ├─ NO  → §5 (wiring), §7 (wrong build env)
                              └─ YES
                                    │
                                    Plate scan triggers the gateway LED?
                                       ├─ NO (LED never lights) → §6 (LED wiring)
                                       ├─ LED stuck on          → §13 (GPIO 2 issue)
                                       ├─ Gateway shows MQTT err → §14
                                       └─ YES → 🎉 working end-to-end
```

## Useful one-liners

```bash
make ps                    # which containers are up
make logs-bridge           # most informative log when debugging the MQTT side
make data                  # NB: works only on the old single-stack — replaced by:
make db-print              # ALL DB tables, formatted
make url                   # current dashboard URL
docker compose -f services/docker-compose.yaml exec mosquitto \
    mosquitto_sub -h localhost -t '#' -v       # see ALL MQTT traffic
```
