# ESP32 firmware

**Three** roles, one codebase, selected at build time via a PlatformIO
environment:

| Environment       | Build flag       | USB (Linux) | What it does                                                       |
|-------------------|------------------|-------------|--------------------------------------------------------------------|
| `esp32_productor` | `-DIS_PRODUCTOR` | `/dev/ttyUSB0` | Reads sensors, drives mist-computing LEDs, sends ESP-NOW frames, publishes raw distance to MQTT |
| `esp32_consumidor`| `-DIS_CONSUMER`  | `/dev/ttyUSB1` | Receives ESP-NOW frames, subscribes to `sensors/ack`, sends ESP-NOW ACK back |
| `esp32_gateway`   | `-DIS_GATEWAY`   | `/dev/ttyUSB2` | Subscribes to `gateway/open`, pulses ENTRY or EXIT LED on each event (barrier simulator) |

[`src/main.c`](../src/main.c) dispatches on the macro and calls one of
`producer_task()`, `consumer_task()`, or `gateway_task()`. All three share
WiFi + NVS initialisation; only producer/consumer need ESP-NOW.

If your USB enumeration differs (e.g. macOS `/dev/cu.usbserial-*`), edit
`upload_port` / `monitor_port` in [`platformio.ini`](../platformio.ini).

## Hardware

### Producer board

| Signal              | GPIO | Notes                                            |
|---------------------|------|--------------------------------------------------|
| HC-SR04 #1 TRIG     | 19   | Output, 3.3 V                                    |
| HC-SR04 #1 ECHO     | 21   | Input — needs voltage divider from 5 V to 3.3 V |
| HC-SR04 #2 TRIG     | 22   |                                                  |
| HC-SR04 #2 ECHO     | 23   | Same voltage divider                             |
| LED S1 OCCUPIED     | 25   | Output, drives LED via ~220 Ω                    |
| LED S1 FREE         | 26   |                                                  |
| LED S2 OCCUPIED     | 27   |                                                  |
| LED S2 FREE         | 33   |                                                  |

**HC-SR04 power**: `VCC` of each sensor must be on the board's **5 V** rail,
not 3V3. The sensor uses 5 V CMOS levels internally and won't trigger
reliably at 3.3 V. The `ECHO` line, however, must be brought down to 3.3 V
before reaching the ESP32 input (1 kΩ + 2 kΩ divider works fine).

**LED wiring**: GPIO → 220 Ω resistor → LED anode (long leg) → LED cathode →
GND. The ESP32 pin sources ~6 mA at this resistor value — safe and bright
enough on a breadboard. Power source is **3.3 V**, not 5 V.

### Consumer board

Just an ESP32 — no sensors, no LEDs. It listens to ESP-NOW and bridges to
MQTT via WiFi.

### Gateway board

| Signal              | GPIO | Notes                                            |
|---------------------|------|--------------------------------------------------|
| ENTRY LED           | 25   | Pulses HIGH on `action="entry"` messages         |
| EXIT  LED           | 26   | Pulses HIGH on `action="exit"` messages          |

Same active-high wiring as the producer LEDs: GPIO → 220 Ω → LED anode →
LED cathode → GND. **Do not use GPIO 2** — it's a strapping pin and the
on-board LED on most DevKit boards, which causes "LED stays on at boot"
and active-low confusion.

## ESP-NOW frame format

Defined in [`include/espnow_config.h`](../include/espnow_config.h):

```c
typedef struct {
    uint8_t  topic;            // 0=handshake, 1=sensor1, 2=sensor2, 99=stack ACK
    float    distance_cm;      // raw cm, -100 = "no object"
    uint32_t timestamp;        // seconds since producer boot
    bool     below_threshold;  // producer's local decision
} espnow_data_t;
```

| Topic ID | Constant                       | Direction         | Used for                                 |
|----------|--------------------------------|-------------------|------------------------------------------|
| 0        | `ESPNOW_TOPIC_HANDSHAKE`       | producer→consumer | Link verification before the stack-handshake test |
| 1        | `ESPNOW_TOPIC_SENSOR1`         | producer→consumer | Sensor 1 readings (test or real)         |
| 2        | `ESPNOW_TOPIC_SENSOR2`         | producer→consumer | Sensor 2 readings (test or real)         |
| 99       | `ESPNOW_TOPIC_STACK_ACK`       | consumer→producer | Stack handshake verified, OK to send real data  |

The consumer **learns the producer's MAC** from the first received frame
and registers it as an ESP-NOW peer before sending the ACK — no hardcoded
MAC is needed on the consumer side.

## Producer FSM

See the full state diagram in [ARCHITECTURE.md](ARCHITECTURE.md#producer-fsm).
Below is what each state actually does on the wire and in memory:

| State                | What runs                                                                                       |
|----------------------|-------------------------------------------------------------------------------------------------|
| `S_BOOT`             | Initial state at `app_main` entry.                                                              |
| `S_ESPNOW_HANDSHAKE` | Sends frame `topic=0` repeatedly until the consumer responds. Logs after every retry attempt.   |
| `S_STACK_HANDSHAKE`    | Loop sending `(topic=1, val=6.0)` then `(topic=2, val=7.0)` every 2 s. **Also publishes the same values to MQTT** so the mqtt_bridge can detect the test. HC-SR04 and LEDs are NOT initialised yet — sensor hardware is gated by the FSM. Exits when an ESP-NOW frame with `topic=99` arrives. |
| `S_RUNNING`          | Initialises GPIO + ultrasonic drivers, then loops every `SENSOR_PERIOD_MS` using `vTaskDelayUntil` for an exact cadence. Each iteration: read S1, acoustic-settling gap (SENSOR_PERIOD_MS/2), read S2, threshold comparison, drive LEDs, send both ESP-NOW frames, publish both MQTT messages. |

### Sensor read logic + hysteresis

```c
if (ultrasonic_measure_cm(&sensorN, 400, &dist) == ESP_OK) {
    last_valid_sN = dist;
    error_count_sN = 0;
    posicion_sN = dist;
} else {
    error_count_sN++;
    if (error_count_sN >= ERROR_THRESHOLD)   // 3 consecutive failures
        posicion_sN = -100.0f;               // → "no object"
    else
        posicion_sN = last_valid_sN;         // keep last good value
}
```

`-100` propagates all the way to the dashboard, which renders "Sin objeto"
and turns the sensor card red. The threshold comparison treats any
non-positive distance as "FREE" (so a lost-object spot lights its FREE LED,
not OCCUPIED).

### Mist-computing decision

After the two reads:

```c
bool below_s1 = (posicion_s1 > 0.0f) && (posicion_s1 < PARKING_THRESHOLD_CM);
bool below_s2 = (posicion_s2 > 0.0f) && (posicion_s2 < PARKING_THRESHOLD_CM);
leds_set_for_sensor(1, below_s1);
leds_set_for_sensor(2, below_s2);
```

That bool is what's sent over ESP-NOW (in `below_threshold`) and what the
mqtt_bridge writes into the database as `space_state.occupied`. The raw
distance is also published to MQTT for the dashboard's debug chart.

## Consumer FSM

See full diagram in [ARCHITECTURE.md](ARCHITECTURE.md#consumer-fsm).

| State                | What runs                                                                                       |
|----------------------|-------------------------------------------------------------------------------------------------|
| `S_BOOT`             | Initial state at `app_main` entry.                                                              |
| `S_MQTT_CONNECTING`  | `esp_mqtt_client_start()` issued. All ESP-NOW frames received in this window are dropped (logged as `[BLOQUEADO]`). |
| `S_WAITING_HANDSHAKE` | Subscribed to `sensors/ack`. Test frames (6.0/7.0) are accepted and logged; real-value frames are skipped to keep the serial output clean. |
| `S_RUNNING`          | Prints the `below_threshold` flag for every incoming frame. **Sticky**: subsequent MQTT disconnect/connect cycles do NOT demote it back to `S_WAITING_HANDSHAKE`. |

### Why "sticky"?

The MQTT client may briefly disconnect (TCP churn, WiFi roaming). The
`MQTT_EVENT_CONNECTED` handler only transitions to `S_WAITING_HANDSHAKE` if
the current state is `S_MQTT_CONNECTING`. Once we've reached `S_RUNNING`,
a reconnect is a no-op and the verified-pipeline flag stays set.

### ACK detection

```c
case MQTT_EVENT_DATA: {
    esp_mqtt_event_handle_t event = event_data;
    if (strncmp(event->topic, MQTT_TOPIC_ACK, event->topic_len) == 0 && !ack_from_web) {
        ack_from_web = true;
        send_espnow_ack_to_producer();   // uses learned producer_mac
        set_state(S_RUNNING);
    }
    break;
}
```

The check `!ack_from_web` is idempotent — retained ACKs arriving on every
reconnect don't trigger duplicate ESP-NOW ACKs back to the producer.

## Gateway role

No FSM — the gateway is a pure stimulus-response service:

1. Connect WiFi (shared init in `main.c`).
2. Init GPIO 25 + GPIO 26 as outputs, both LOW.
3. Spawn a worker task `gateway_pulse_task` that waits on a FreeRTOS queue.
4. Start the MQTT client; subscribe to `gateway/open` on `MQTT_EVENT_CONNECTED`.
5. On each `MQTT_EVENT_DATA`: parse the JSON payload with cJSON, push a
   `pulse_request_t` onto the queue.
6. The worker pulls the request, decides ENTRY vs EXIT based on
   `req.action`, drives the corresponding LED HIGH for `duration_ms`, then
   LOW again.

Doing the GPIO pulse from a separate task (not directly inside the MQTT
event handler) keeps the MQTT event loop unblocked — back-to-back entry+exit
events queue up and play out in order without dropping messages.

### Expected MQTT payload

```json
{
  "action":       "entry" | "exit",
  "plate":        "1234ABC",
  "space_id":     "A1",
  "duration_ms":  5000
}
```

`duration_ms` is optional — missing or invalid values default to
`GATE_OPEN_DURATION_MS`. Unknown `action` values pulse the ENTRY LED.

## Build / flash / monitor

All from the project root via the Makefile:

```bash
make build             # compile all three firmwares
make build-producer    # producer only
make build-consumer    # consumer only
make build-gateway     # gateway only

make upload-producer   # flash + open serial monitor on the producer (ttyUSB0)
make upload-consumer   # flash + open serial monitor on the consumer (ttyUSB1)
make upload-gateway    # flash + open serial monitor on the gateway  (ttyUSB2)

make monitor-producer  # just monitor (no flash)
make monitor-consumer  # just monitor
make monitor-gateway   # just monitor

make mqtt-gate         # publish a fake gateway/open (entry, plate=TEST, 3 s)
```

`make upload` flashes ALL THREE boards in one go (without opening a monitor —
you can't watch three serials at once).

## Source-file map

| File                                                  | Role                                                |
|-------------------------------------------------------|-----------------------------------------------------|
| [`src/main.c`](../src/main.c)                         | Role dispatcher, MAC printout, ESP-NOW init         |
| [`src/producer_sensors.c`](../src/producer_sensors.c) | Producer FSM + sensor loop + LEDs + MQTT publish    |
| [`src/consumer_sensors.c`](../src/consumer_sensors.c) | Consumer FSM + MQTT subscribe + ESP-NOW ACK back    |
| [`src/gateway_task.c`](../src/gateway_task.c)         | Gateway MQTT subscriber + ENTRY/EXIT LED pulse      |
| [`src/espnow_config.c`](../src/espnow_config.c)       | Bidirectional send/recv, peer auto-registration     |
| [`src/ultrasonic.c`](../src/ultrasonic.c)             | HC-SR04 trigger/echo timing                         |
| [`src/gpio_config.c`](../src/gpio_config.c)           | TRIG/ECHO/LED pin setup + `leds_set_for_sensor()`   |
| [`src/wifi.c`](../src/wifi.c)                         | STA-mode connect + event group                      |
| [`src/nvs_config.c`](../src/nvs_config.c)             | NVS init (required by WiFi)                         |
| [`src/chip_info.c`](../src/chip_info.c)               | One-shot diagnostic printout on boot                |
