#!/usr/bin/env python3
"""
web_service — dashboard host + thin HTTP proxy to pipeline_service and db_service.

The entry/exit workflow is:

  • The browser asks /api/status for the current free spots before each scan.
  • The user picks one free spot and uploads an image.
  • /api/scan forwards the image to pipeline_service, then (on success) calls
    db_service to insert an active_visit linked to the chosen space_id, which
    also occupies that spot atomically.
  • /api/plates/<id>/exit closes the visit and frees its linked spot atomically.

The web tier holds *no* business state — db_service is the source of truth.

Routes:
  GET    /                              dashboard (static/index.html)
  GET    /api/status                    {capacity, active, full, free_spaces, ...}
  GET    /api/spaces                    proxied → db_service
  GET    /api/spaces/<space_id>/history proxied → db_service
  GET    /api/plates/active             proxied → db_service
  GET    /api/plates/history            proxied → db_service
  POST   /api/scan                      multipart image + form 'space_id'
  POST   /api/plates/<id>/exit          proxied → db_service
"""

import json
import os
import requests
from flask import Flask, jsonify, request, send_from_directory
import paho.mqtt.publish as mqtt_publish

PIPELINE_URL = os.environ.get("PIPELINE_URL", "http://pipeline:5000")
DB_URL       = os.environ.get("DB_URL",       "http://db:5001")
BRIDGE_URL   = os.environ.get("BRIDGE_URL",   "http://mqtt_bridge:5002")
PORT         = int(os.environ.get("WEB_PORT", 8080))

# MQTT — only used to notify the gateway ESP32. Fire-and-forget publishes
# via paho.mqtt.publish.single() avoid keeping a long-lived client around.
MQTT_HOST          = os.environ.get("MQTT_BROKER_HOST", "mosquitto")
MQTT_PORT          = int(os.environ.get("MQTT_BROKER_PORT", 1883))
GATEWAY_TOPIC      = os.environ.get("GATEWAY_TOPIC",     "gateway/open")
GATE_DURATION_MS   = int(os.environ.get("GATE_DURATION_MS", 5000))


def publish_gate_event(action: str, plate: str | None, space_id: str | None,
                       duration_ms: int = GATE_DURATION_MS) -> None:
    """Notify the gateway ESP32 to pulse its LED. Best-effort — never crashes
    the caller; the web request succeeds regardless of broker availability."""
    payload = json.dumps({
        "action":      action,            # "entry" | "exit"
        "plate":       plate or "",
        "space_id":    space_id or "",
        "duration_ms": int(duration_ms),
    })
    try:
        mqtt_publish.single(
            GATEWAY_TOPIC, payload,
            hostname=MQTT_HOST, port=MQTT_PORT,
            qos=1, retain=False,
        )
        print(f"[web] gateway/open published: {payload}")
    except Exception as e:
        print(f"[web] gateway publish failed ({e}) — continuing")


def publish_status_online() -> None:
    """One-shot retained publish of status/web on startup. We're not running
    a persistent MQTT client here, so there is no LWT — the bridge knows the
    web is up via this announcement and the mqtt_bridge container's
    `depends_on` order."""
    try:
        mqtt_publish.single(
            "status/web",
            json.dumps({"online": True}),
            hostname=MQTT_HOST, port=MQTT_PORT,
            qos=1, retain=True,
        )
        print("[web] status/web → online")
    except Exception as e:
        print(f"[web] status publish failed ({e}) — continuing")

app = Flask(__name__, static_folder="static")


def _proxy(method: str, url: str, **kwargs):
    """Forward a request and re-emit the response verbatim as JSON."""
    r = requests.request(method, url, timeout=15, **kwargs)
    return (r.text, r.status_code, {"Content-Type": "application/json"})


# ── dashboard ─────────────────────────────────────────────────────────────────
@app.route("/")
def index():
    return send_from_directory("static", "index.html")


# ── status (UI bootstrap on every poll) ───────────────────────────────────────
@app.route("/api/status")
def status():
    try:
        r = requests.get(f"{DB_URL}/stats", timeout=5)
        r.raise_for_status()
        return jsonify(r.json())
    except Exception as e:
        return jsonify({
            "error":       f"DB unavailable: {e}",
            "capacity":    0, "active": 0, "full": False, "free_spaces": [],
        }), 502


# ── thin proxies ──────────────────────────────────────────────────────────────
@app.route("/api/spaces")
def api_spaces():
    return _proxy("GET", f"{DB_URL}/spaces")


@app.route("/api/plates/active")
def api_plates_active():
    return _proxy("GET", f"{DB_URL}/plates/active")


@app.route("/api/plates/history")
def api_plates_history():
    return _proxy("GET", f"{DB_URL}/plates/history", params=request.args)


@app.route("/api/spaces/<space_id>/history")
def api_space_history(space_id):
    return _proxy("GET", f"{DB_URL}/spaces/{space_id}/history", params=request.args)


# Live MQTT sensor feed (powers the "Sensores en vivo" section at the bottom)
@app.route("/api/sensors")
def api_sensors():
    try:
        r = requests.get(f"{BRIDGE_URL}/data", timeout=3)
        r.raise_for_status()
        return jsonify(r.json())
    except Exception as e:
        return jsonify({"error": f"bridge unavailable: {e}", "current": {}, "history": [], "handshake": "pending", "components": {}}), 502


# ── scan: image + space_id → pipeline → db ────────────────────────────────────
@app.route("/api/scan", methods=["POST"])
def api_scan():
    if "image" not in request.files:
        return jsonify({"error": "Missing 'image' field"}), 400

    space_id = (request.form.get("space_id") or "").strip()
    if not space_id:
        return jsonify({"error": "Missing 'space_id' field"}), 400

    # Verify the chosen spot is currently free (capacity gate + spot-level gate)
    try:
        stats = requests.get(f"{DB_URL}/stats", timeout=5).json()
    except Exception as e:
        return jsonify({"error": f"DB unavailable: {e}"}), 502

    if stats.get("full"):
        return jsonify({"error": "Parking is full"}), 409
    if space_id not in stats.get("free_spaces", []):
        return jsonify({"error": f"Space '{space_id}' is not currently free"}), 409

    # Forward image to the pipeline
    f     = request.files["image"]
    files = {"image": (f.filename or "frame.jpg", f.stream, f.mimetype or "image/jpeg")}
    try:
        pr = requests.post(f"{PIPELINE_URL}/scan", files=files, timeout=60)
        pr.raise_for_status()
    except Exception as e:
        return jsonify({"error": f"Pipeline unavailable: {e}"}), 502

    pipeline_result = pr.json()
    plates          = pipeline_result.get("plates", [])

    stored = []
    if plates:
        # Highest-confidence plate wins (one car per scan)
        best = max(plates, key=lambda p: p.get("confidence", 0))
        if best.get("plate"):
            try:
                dr = requests.post(
                    f"{DB_URL}/plates",
                    json={
                        "plate":      best["plate"],
                        "confidence": best.get("confidence", 0),
                        "space_id":   space_id,
                    },
                    timeout=5,
                )
                if dr.status_code >= 400:
                    return jsonify({
                        "error":    dr.json().get("error", "DB rejected the visit"),
                        "pipeline": pipeline_result,
                    }), dr.status_code
                stored.append(dr.json())
            except Exception as e:
                return jsonify({"error": f"DB unavailable: {e}"}), 502

    # Open the gate iff we actually stored a plate
    if stored:
        publish_gate_event("entry", stored[0].get("plate"), space_id)

    return jsonify({
        "pipeline": pipeline_result,
        "stored":   stored,
        "count":    len(stored),
        "space_id": space_id,
    })


# ── plate exit (opens the gate then forwards to db_service) ──────────────────
@app.route("/api/plates/<int:plate_id>/exit", methods=["POST"])
def api_plate_exit(plate_id):
    try:
        r = requests.post(f"{DB_URL}/plates/{plate_id}/exit", timeout=5)
    except Exception as e:
        return jsonify({"error": f"DB unavailable: {e}"}), 502

    if r.ok:
        body = r.json() if r.text else {}
        publish_gate_event("exit", body.get("plate"), body.get("space_id"))

    return (r.text, r.status_code, {"Content-Type": "application/json"})


if __name__ == "__main__":
    publish_status_online()
    app.run(host="0.0.0.0", port=PORT, debug=False, threaded=True)
