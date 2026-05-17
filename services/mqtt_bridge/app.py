#!/usr/bin/env python3
"""
mqtt_bridge — four jobs in one process:

  1. Stack-handshake ACK.
     Subscribes to MQTT and, the first time it sees the producer's test
     values (sensors/posicion1 == 6.0 AND sensors/posicion2 == 7.0),
     publishes `{"ready": true}` to `sensors/ack` (retained, QoS 1) so
     the ESP32 consumer can flip the producer out of S_STACK_HANDSHAKE.

  2. Sensor → DB.
     Every real reading carries a `below_threshold` flag. The bridge maps
     sensor index → parking space id and POSTs the result to
     db_service:5001/spaces/<space_id>, which updates `space_state`.

  3. Component presence tracking.
     Subscribes to `status/+` so every MQTT participant that publishes its
     own `status/<role>` retained message shows up in /data["components"].
     The bridge also publishes its own `status/bridge` with a Last Will so
     downstream clients know if it crashes.

  4. Live sensor HTTP feed.
     Maintains an in-memory ring buffer of the last N readings and serves
     it as JSON via `GET /data` so the web_service can embed a live
     sensor section in the dashboard.

Endpoints:
  GET  /health
  GET  /data    → {current, history, handshake, components}
"""

import json
import os
import threading
import time
from collections import deque
from datetime import datetime, timezone

import paho.mqtt.client as mqtt
import requests
from flask import Flask, jsonify

# ── Config ────────────────────────────────────────────────────────────────────
BROKER_HOST    = os.environ.get("MQTT_BROKER_HOST", "mosquitto")
BROKER_PORT    = int(os.environ.get("MQTT_BROKER_PORT", 1883))
DB_URL         = os.environ.get("DB_URL", "http://db:5001")
HTTP_PORT      = int(os.environ.get("BRIDGE_PORT", 5002))
HISTORY_LIMIT  = int(os.environ.get("HISTORY_SIZE_LIMIT", 200))

TOPIC_S1     = "sensors/posicion1"
TOPIC_S2     = "sensors/posicion2"
TOPIC_ACK    = "sensors/ack"
TOPIC_STATUS = "status/+"
OWN_STATUS   = "status/bridge"

# Sensor index → parking space mapping (matches user_config.h: A1, A2)
SPACE_FOR_TOPIC = {
    TOPIC_S1: os.environ.get("SPACE_FOR_S1", "A1"),
    TOPIC_S2: os.environ.get("SPACE_FOR_S2", "A2"),
}

# Stack-handshake test values (must match STACK_HANDSHAKE_VALUE_S{1,2} in
# include/espnow_config.h on the ESP32).
STACK_HANDSHAKE_S1 = 6.0
STACK_HANDSHAKE_S2 = 7.0

# ── State ─────────────────────────────────────────────────────────────────────
state_lock          = threading.Lock()
current             = {}                            # topic → dict
history             = deque(maxlen=HISTORY_LIMIT)   # list of dicts
handshake_seen_s1   = False
handshake_seen_s2   = False
handshake_acked     = False
last_space_state    = {}                            # space_id → bool
components          = {}                            # role → {online, ts}


def now_iso() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


# ── DB update ─────────────────────────────────────────────────────────────────
def update_space_state(space_id: str, below_threshold: bool):
    """POST the sensor reading to db_service. Best-effort: never crashes the loop."""
    global last_space_state
    if last_space_state.get(space_id) == below_threshold:
        return  # no change; skip the round-trip
    try:
        r = requests.post(
            f"{DB_URL}/spaces/{space_id}",
            json={"occupied": below_threshold, "source": "sensor"},
            timeout=3,
        )
        if r.ok:
            last_space_state[space_id] = below_threshold
            print(f"[bridge] space_state.{space_id} → occupied={below_threshold}")
        else:
            print(f"[bridge] DB rejected update {space_id}: {r.status_code} {r.text}")
    except Exception as e:
        print(f"[bridge] DB unreachable ({e}); will retry on next reading")


# ── Stack-handshake ACK ───────────────────────────────────────────────────────
def maybe_publish_ack(client: "mqtt.Client"):
    global handshake_acked
    if handshake_acked:
        return
    if handshake_seen_s1 and handshake_seen_s2:
        handshake_acked = True
        payload = json.dumps({"ready": True, "timestamp": now_iso()})
        client.publish(TOPIC_ACK, payload, qos=1, retain=True)
        print(f"[bridge] ✅ Stack handshake verified — ACK sent to {TOPIC_ACK}")


# ── MQTT callbacks ────────────────────────────────────────────────────────────
def on_connect(client, userdata, flags, reason_code, properties=None):
    print(f"[bridge] Connected to {BROKER_HOST}:{BROKER_PORT} (rc={reason_code})")
    client.subscribe("sensors/#")
    client.subscribe(TOPIC_STATUS)
    # Announce our own presence (overrides the LWT that's already set)
    client.publish(
        OWN_STATUS,
        json.dumps({"online": True, "ts": now_iso()}),
        qos=1, retain=True,
    )


def handle_status(role: str, payload: dict):
    components[role] = {
        "online": bool(payload.get("online", False)),
        "ts":     payload.get("ts"),
    }
    state = "ONLINE" if components[role]["online"] else "OFFLINE"
    print(f"[bridge] status/{role} → {state}")


def on_message(client, userdata, msg):
    global handshake_seen_s1, handshake_seen_s2

    topic = msg.topic
    try:
        payload = json.loads(msg.payload.decode())
    except (json.JSONDecodeError, UnicodeDecodeError):
        return

    # Component presence (status/producer, status/consumer, status/gateway, …)
    if topic.startswith("status/"):
        role = topic.split("/", 1)[1]
        with state_lock:
            handle_status(role, payload)
        return

    # Ignore our own ACK and any other non-sensor topics from here on
    if topic not in (TOPIC_S1, TOPIC_S2):
        return

    value = payload.get("value")
    below = payload.get("below_threshold", None)
    ts    = payload.get("timestamp", 0)
    if value is None:
        return

    # Stack-handshake detection (works whether or not below_threshold is present)
    if topic == TOPIC_S1 and value == STACK_HANDSHAKE_S1:
        handshake_seen_s1 = True
    if topic == TOPIC_S2 and value == STACK_HANDSHAKE_S2:
        handshake_seen_s2 = True
    maybe_publish_ack(client)

    # Update in-memory history (for the dashboard's live section).
    # datetime.now() (no tz arg) → local time, controlled by the container's
    # TZ env var (set in docker-compose.yaml, default Europe/Madrid).
    entry = {
        "topic":            topic,
        "value":            value,
        "below_threshold":  below,
        "timestamp":        datetime.now().strftime("%H:%M:%S"),
        "raw_ts":           ts,
    }
    with state_lock:
        current[topic] = entry
        history.append(entry)

    # Push the boolean to db_service (skipped if no change since last reading)
    if below is not None:
        space_id = SPACE_FOR_TOPIC.get(topic)
        if space_id:
            update_space_state(space_id, bool(below))


# ── HTTP app ──────────────────────────────────────────────────────────────────
app = Flask(__name__)


@app.route("/health")
def health():
    return jsonify({
        "service":           "mqtt_bridge",
        "status":            "online",
        "broker":            f"{BROKER_HOST}:{BROKER_PORT}",
        "handshake_acked":   handshake_acked,
        "history_size":      len(history),
        "components":        components,
    })


@app.route("/data")
def data():
    with state_lock:
        return jsonify({
            "current":     current,
            "history":     list(history),
            "handshake":   "ok" if handshake_acked else "pending",
            "components":  dict(components),
        })


# ── MQTT loop in a background thread ──────────────────────────────────────────
def mqtt_loop():
    client = mqtt.Client(callback_api_version=mqtt.CallbackAPIVersion.VERSION2)
    # Last Will: if the bridge dies, the broker auto-publishes "online: false"
    # on our status topic, so other watchers can react.
    client.will_set(
        OWN_STATUS,
        json.dumps({"online": False, "ts": None}),
        qos=1, retain=True,
    )
    client.on_connect = on_connect
    client.on_message = on_message
    while True:
        try:
            client.connect(BROKER_HOST, BROKER_PORT, keepalive=60)
            break
        except Exception as e:
            print(f"[bridge] Broker not ready ({e}); retrying in 5 s…")
            time.sleep(5)
    client.loop_forever()


if __name__ == "__main__":
    t = threading.Thread(target=mqtt_loop, daemon=True)
    t.start()
    app.run(host="0.0.0.0", port=HTTP_PORT, debug=False, threaded=True)
