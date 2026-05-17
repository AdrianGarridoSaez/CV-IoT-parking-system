#!/usr/bin/env python3
"""
db_service — REST API over a single SQLite file held on a host bind mount.

Tables:
  active_visits  — cars currently in the lot; each row is linked to a
                   specific parking spot (space_id) for the duration of the
                   visit
  plate_events   — historical audit log; one row is written on every exit,
                   carrying the same space_id the car was parked in
  space_state    — current occupied state per parking spot (driven by
                   entry/exit; later by ESP32 MQTT booleans)
  space_events   — full history of every space_state change (for statistics)

Endpoints:
  GET    /health
  GET    /plates/active                    list cars currently in the lot
  GET    /plates/history                   full plate_events log
  POST   /plates                           {plate, confidence, space_id}
                                           creates active visit (does NOT change space_state)
  POST   /plates/<id>/exit                 closes visit (does NOT change space_state)
  GET    /spaces                           current space_state rows
  GET    /spaces/<space_id>                {occupied: bool} — sensor-driven update
                                           (only the mqtt_bridge calls this)
  GET    /spaces/<space_id>/history        history of state changes for one spot
  GET    /stats                            small summary numbers for the UI

Authority split:
  - space_state is sensor-driven (mqtt_bridge → POST /spaces/<id>).
  - active_visits is camera-driven (web → /plates and /plates/<id>/exit).
  - They are intentionally independent: a plate stays linked to its spot
    until the user clicks Exit, regardless of what the sensor sees.
"""

import os
import sqlite3
from datetime import datetime, timezone
from pathlib import Path

from flask import Flask, jsonify, request

DB_PATH = os.environ.get("SQLITE_DB_PATH", "/data/iot_parking.db")
PORT    = int(os.environ.get("DB_PORT", 5001))
SPACES  = [s.strip() for s in os.environ.get("PARKING_SPACES", "A1,A2").split(",") if s.strip()]

Path(DB_PATH).parent.mkdir(parents=True, exist_ok=True)


def _now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def get_db() -> sqlite3.Connection:
    conn = sqlite3.connect(DB_PATH, timeout=10, check_same_thread=False)
    conn.row_factory = sqlite3.Row
    conn.execute("PRAGMA journal_mode=WAL")
    conn.execute("PRAGMA foreign_keys=ON")
    return conn


def _ensure_column(conn, table: str, column: str, typedef: str) -> None:
    """Add a column to an existing table if it isn't there yet (no-op otherwise)."""
    cols = {row["name"] for row in conn.execute(f"PRAGMA table_info({table})")}
    if column not in cols:
        conn.execute(f"ALTER TABLE {table} ADD COLUMN {column} {typedef}")


def init_db() -> None:
    conn = get_db()
    conn.executescript("""
        CREATE TABLE IF NOT EXISTS active_visits (
            id          INTEGER PRIMARY KEY AUTOINCREMENT,
            plate       TEXT,
            confidence  REAL,
            entry_ts    TEXT NOT NULL,
            space_id    TEXT
        );

        CREATE TABLE IF NOT EXISTS plate_events (
            id          INTEGER PRIMARY KEY AUTOINCREMENT,
            plate       TEXT,
            confidence  REAL,
            entry_ts    TEXT NOT NULL,
            exit_ts     TEXT NOT NULL,
            space_id    TEXT
        );
        CREATE INDEX IF NOT EXISTS idx_plate_events_exit ON plate_events(exit_ts);

        CREATE TABLE IF NOT EXISTS space_state (
            space_id    TEXT PRIMARY KEY,
            occupied    INTEGER NOT NULL DEFAULT 0,
            updated_at  TEXT NOT NULL
        );

        CREATE TABLE IF NOT EXISTS space_events (
            id          INTEGER PRIMARY KEY AUTOINCREMENT,
            space_id    TEXT NOT NULL,
            occupied    INTEGER NOT NULL,
            ts          TEXT NOT NULL,
            source      TEXT NOT NULL DEFAULT 'manual'
        );
        CREATE INDEX IF NOT EXISTS idx_space_events_space ON space_events(space_id, ts);
    """)
    # Migrate older DBs (created before the space_id columns existed)
    _ensure_column(conn, "active_visits", "space_id", "TEXT")
    _ensure_column(conn, "plate_events",  "space_id", "TEXT")

    # Seed configured spots as FREE if missing
    for sid in SPACES:
        conn.execute(
            "INSERT OR IGNORE INTO space_state(space_id, occupied, updated_at) VALUES(?,?,?)",
            (sid, 0, _now()),
        )
    conn.commit()
    conn.close()


init_db()

app = Flask(__name__)


@app.route("/health")
def health():
    return jsonify({"service": "db", "status": "online", "db": DB_PATH, "spaces": SPACES})


# ── plates ────────────────────────────────────────────────────────────────────
@app.route("/plates/active", methods=["GET"])
def plates_active():
    conn = get_db()
    rows = conn.execute(
        "SELECT id, plate, confidence, entry_ts, space_id "
        "FROM active_visits ORDER BY entry_ts DESC"
    ).fetchall()
    conn.close()
    return jsonify([dict(r) for r in rows])


@app.route("/plates/history", methods=["GET"])
def plates_history():
    limit = min(int(request.args.get("limit", 100)), 500)
    conn  = get_db()
    rows  = conn.execute(
        "SELECT id, plate, confidence, entry_ts, exit_ts, space_id "
        "FROM plate_events ORDER BY exit_ts DESC LIMIT ?",
        (limit,),
    ).fetchall()
    conn.close()
    return jsonify([dict(r) for r in rows])


@app.route("/plates", methods=["POST"])
def plates_create():
    data       = request.get_json(silent=True) or {}
    plate      = data.get("plate")
    confidence = data.get("confidence", 0)
    space_id   = data.get("space_id")

    if not plate:
        return jsonify({"error": "Missing 'plate' field"}), 400
    if not space_id:
        return jsonify({"error": "Missing 'space_id' field"}), 400
    if space_id not in SPACES:
        return jsonify({"error": f"Unknown space '{space_id}'"}), 404

    conn = get_db()

    # Reject if the spot is already taken by another plate (active_visits is the
    # camera-side record). NOTE: we do NOT block based on space_state — that's
    # sensor data and may legitimately differ from the plate record.
    busy = conn.execute(
        "SELECT id FROM active_visits WHERE space_id=?", (space_id,)
    ).fetchone()
    if busy:
        conn.close()
        return jsonify({"error": f"Space '{space_id}' already has an active plate"}), 409

    now = _now()
    cur = conn.execute(
        "INSERT INTO active_visits(plate, confidence, entry_ts, space_id) VALUES(?,?,?,?)",
        (plate, float(confidence), now, space_id),
    )
    new_id = cur.lastrowid

    # NOTE: we intentionally do NOT touch space_state here. The sensor owns it,
    # and the mqtt_bridge will update it as the car physically arrives.

    visit = conn.execute(
        "SELECT id, plate, confidence, entry_ts, space_id FROM active_visits WHERE id=?",
        (new_id,),
    ).fetchone()
    conn.commit()
    conn.close()
    return jsonify(dict(visit)), 201


@app.route("/plates/<int:plate_id>/exit", methods=["POST"])
def plate_exit(plate_id: int):
    conn = get_db()
    row  = conn.execute(
        "SELECT plate, confidence, entry_ts, space_id FROM active_visits WHERE id=?",
        (plate_id,),
    ).fetchone()

    if not row:
        conn.close()
        return jsonify({"error": f"No active visit with id={plate_id}"}), 404

    exit_ts  = _now()
    space_id = row["space_id"]

    cur = conn.execute(
        "INSERT INTO plate_events(plate, confidence, entry_ts, exit_ts, space_id) "
        "VALUES(?,?,?,?,?)",
        (row["plate"], row["confidence"], row["entry_ts"], exit_ts, space_id),
    )
    history_id = cur.lastrowid
    conn.execute("DELETE FROM active_visits WHERE id=?", (plate_id,))

    # NOTE: we intentionally do NOT touch space_state here. The sensor owns it.
    # If the car physically left, the sensor will free the spot via mqtt_bridge.

    conn.commit()
    conn.close()

    return jsonify({
        "id":         history_id,
        "plate":      row["plate"],
        "confidence": row["confidence"],
        "entry_ts":   row["entry_ts"],
        "exit_ts":    exit_ts,
        "space_id":   space_id,
    })


# ── spaces ────────────────────────────────────────────────────────────────────
@app.route("/spaces", methods=["GET"])
def spaces_list():
    conn = get_db()
    rows = conn.execute(
        "SELECT space_id, occupied, updated_at FROM space_state ORDER BY space_id"
    ).fetchall()
    conn.close()
    return jsonify([dict(r) for r in rows])


@app.route("/spaces/<space_id>", methods=["POST"])
def space_update(space_id: str):
    """Sensor-driven occupancy update. Body: {"occupied": <bool>, "source": "sensor"}."""
    if space_id not in SPACES:
        return jsonify({"error": f"Unknown space '{space_id}'"}), 404

    data = request.get_json(silent=True) or {}
    if "occupied" not in data:
        return jsonify({"error": "Missing 'occupied' field"}), 400

    occupied = 1 if data["occupied"] else 0
    source   = data.get("source", "sensor")
    now      = _now()

    conn = get_db()
    cur  = conn.execute("SELECT occupied FROM space_state WHERE space_id=?", (space_id,))
    prev = cur.fetchone()

    conn.execute(
        "UPDATE space_state SET occupied=?, updated_at=? WHERE space_id=?",
        (occupied, now, space_id),
    )

    # Only log a space_event if the value actually changed (avoid noise).
    if prev is None or prev["occupied"] != occupied:
        conn.execute(
            "INSERT INTO space_events(space_id, occupied, ts, source) VALUES(?,?,?,?)",
            (space_id, occupied, now, source),
        )

    conn.commit()
    conn.close()
    return jsonify({"space_id": space_id, "occupied": bool(occupied), "updated_at": now, "source": source})


@app.route("/spaces/<space_id>/history", methods=["GET"])
def space_history(space_id: str):
    limit = min(int(request.args.get("limit", 100)), 500)
    conn  = get_db()
    rows  = conn.execute(
        "SELECT id, space_id, occupied, ts, source FROM space_events "
        "WHERE space_id=? ORDER BY ts DESC LIMIT ?",
        (space_id, limit),
    ).fetchall()
    conn.close()
    return jsonify([dict(r) for r in rows])


# ── stats ─────────────────────────────────────────────────────────────────────
@app.route("/stats", methods=["GET"])
def stats():
    conn = get_db()
    active        = conn.execute("SELECT COUNT(*) AS n FROM active_visits").fetchone()["n"]
    history       = conn.execute("SELECT COUNT(*) AS n FROM plate_events").fetchone()["n"]
    space_events  = conn.execute("SELECT COUNT(*) AS n FROM space_events").fetchone()["n"]
    # free_spaces = spots whose SENSOR says free AND no active plate is bound to them.
    bound_to_plate = {
        r["space_id"]
        for r in conn.execute("SELECT DISTINCT space_id FROM active_visits WHERE space_id IS NOT NULL")
    }
    free = [
        r["space_id"]
        for r in conn.execute(
            "SELECT space_id FROM space_state WHERE occupied=0 ORDER BY space_id"
        )
        if r["space_id"] not in bound_to_plate
    ]
    capacity = len(SPACES)
    conn.close()
    return jsonify({
        "active":       active,
        "history":      history,
        "space_events": space_events,
        "capacity":     capacity,
        "full":         len(free) == 0,
        "free_spaces":  free,
    })


if __name__ == "__main__":
    app.run(host="0.0.0.0", port=PORT, debug=False, threaded=True)
