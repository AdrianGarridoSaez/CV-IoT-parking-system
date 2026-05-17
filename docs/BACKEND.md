# Backend — 5 Docker services

Everything that runs on the host (laptop) lives in one Docker Compose file:
[`services/docker-compose.yaml`](../services/docker-compose.yaml). Five
containers, one shared bridge network created automatically by Compose.

| Service           | Image                | Built from              | Host port | Role                                      |
|-------------------|----------------------|--------------------------|-----------|-------------------------------------------|
| `mosquitto`       | `eclipse-mosquitto`  | (public image)           | 1883, 9001 | MQTT broker                               |
| `mqtt_bridge`     | (built locally)      | `services/mqtt_bridge/`  | —          | Sensor → DB + stack-handshake ACK + component presence + live history |
| `pipeline`        | (built locally)      | `services/pipeline_service/` | 5000   | YOLO + EasyOCR plate recognition          |
| `db`              | (built locally)      | `services/db_service/`   | 5001       | Flask + SQLite                            |
| `web`             | (built locally)      | `services/web_service/`  | 8080       | Dashboard + `/api/*` proxy                |

All Python services use Python 3.11 slim. The `pipeline` image is the
heaviest (~1 GB with YOLO weights and torch); the others are tiny.

Run from the project root via the Makefile:

```bash
make stack-rebuild   # build all images + start
make up              # start without rebuild
make down            # stop + remove containers
make ps              # status
make logs            # tail all logs
make logs-<svc>      # tail one (mosquitto/bridge/pipeline/db/web)
```

---

## 1. mosquitto — MQTT broker

Configuration: [`services/mosquitto/config/mosquitto.conf`](../services/mosquitto/config/mosquitto.conf)

```conf
listener 1883
allow_anonymous true
persistence false
log_dest stdout

listener 9001
protocol websockets
allow_anonymous true
```

| Setting              | Why                                                                  |
|----------------------|----------------------------------------------------------------------|
| `listener 1883`      | Standard MQTT TCP listener for ESP32s and the bridge.                 |
| `listener 9001`      | Optional — MQTT-over-WebSocket for future browser-based clients.     |
| `allow_anonymous true` | No auth — fine for a LAN lab; tighten with `password_file` for prod. |
| `persistence false`  | Retained messages live only in RAM; restart = clean slate.            |
| `log_dest stdout`    | Docker captures broker logs; `make logs-broker` to view.              |

The compose mount is config-only and read-only:

```yaml
volumes:
  - ./mosquitto/config:/mosquitto/config:ro
```

No data or log directories mounted from the host — that avoids the
permission trap where Docker auto-creates root-owned directories that the
internal `mosquitto` user (UID 1883) can't write to.

### Topics published / subscribed by other components

| Topic                  | Direction                                  | Payload                                                                | Retained |
|------------------------|--------------------------------------------|------------------------------------------------------------------------|----------|
| `sensors/posicion1`    | ESP32 producer → broker → mqtt_bridge      | `{"value":<float cm>, "below_threshold":<bool>, "timestamp":<int>}`    | yes (QoS 1) |
| `sensors/posicion2`    | ESP32 producer → broker → mqtt_bridge      | same shape                                                              | yes (QoS 1) |
| `sensors/ack`          | mqtt_bridge → broker → ESP32 consumer      | `{"ready":true, "timestamp":"<ISO>"}`                                  | yes (QoS 1) |
| `gateway/open`         | web_service → broker → ESP32 gateway       | `{"action":"entry"\|"exit", "plate":"…", "space_id":"…", "duration_ms":5000}` | no (QoS 1) |

The ACK is **retained** so that whenever the consumer reconnects it
immediately receives the latest pipeline status without waiting for another
publish. The gateway message is *not* retained — barrier events are
discrete one-shots; a reconnected gateway shouldn't replay an old open.

### Debug commands

```bash
make mqtt-sub          # subscribe to sensors/# inside the broker container
make mqtt-ack          # publish a manual ACK (skips the handshake)
make mqtt-test-s1      # inject a fake producer test frame on sensors/posicion1
make mqtt-test-s2      # same on sensors/posicion2
make mqtt-gate         # publish a fake gateway/open (entry, 3 s pulse)
```

---

## 2. mqtt_bridge — sensor → DB + stack-handshake ACK + presence + live history

Source: [`services/mqtt_bridge/app.py`](../services/mqtt_bridge/app.py)

The bridge has four concurrent jobs running in one process:

### Job 1: stack-handshake ACK

Subscribes to `sensors/#`. The first time it sees both:

- `sensors/posicion1` with `value == STACK_HANDSHAKE_S1` (6.0)
- `sensors/posicion2` with `value == STACK_HANDSHAKE_S2` (7.0)

it publishes `{"ready": true, "timestamp": "<ISO>"}` to `sensors/ack`
with **QoS 1 + retain**. Idempotent — never re-publishes unless the bridge
container restarts (or `make dashboard-clean` clears the retained message).

### Job 2: sensor → DB

For every reading carrying a `below_threshold` field:

```python
space_id = SPACE_FOR_TOPIC[topic]            # "A1" or "A2"
if below_threshold != last_seen[space_id]:   # only on change
    requests.post(f"{DB_URL}/spaces/{space_id}",
                  json={"occupied": below_threshold, "source": "sensor"})
```

The "only on change" guard avoids spamming `space_events` with identical rows.

### Job 3: component presence (`status/+`)

Subscribes to `status/+` to track which clients are online. Each ESP32 role
plus the bridge itself publishes a retained `{"online": true|false}` on its
own `status/<role>` topic. The bridge also registers a **MQTT Last Will and
Testament** for `status/bridge`, so a crashed bridge appears offline to any
other watcher.

The latest payload per role is stored in memory and surfaced in `/data`
under `components`.

### Job 4: live sensor HTTP feed

A 200-entry ring buffer of recent readings, plus the component map, exposed
via Flask:

```http
GET /data
{
  "current":    { "sensors/posicion1": {value, below_threshold, timestamp, raw_ts}, ... },
  "history":    [ {topic, value, below_threshold, timestamp, raw_ts}, ... ],
  "handshake":  "pending" | "ok",
  "components": { "producer": {"online": true, "ts": "..."}, ... }
}
```

This is what the dashboard's "Sensores en vivo" section polls (proxied via
`web → /api/sensors`).

### Configuration (compose env vars)

| Variable             | Default                 | Meaning                                                |
|----------------------|-------------------------|--------------------------------------------------------|
| `MQTT_BROKER_HOST`   | `mosquitto`             | Hostname inside the Docker network                     |
| `MQTT_BROKER_PORT`   | `1883`                  | Broker TCP port                                        |
| `DB_URL`             | `http://db:5001`        | Where to POST sensor updates                           |
| `BRIDGE_PORT`        | `5002`                  | HTTP port for `/data` and `/health` (internal only)    |
| `SPACE_FOR_S1`       | `A1`                    | Maps `sensors/posicion1` → space_id                    |
| `SPACE_FOR_S2`       | `A2`                    | Maps `sensors/posicion2` → space_id                    |
| `TZ`                 | `${TZ:-Europe/Madrid}`  | Timezone for chart-label timestamps (local time)       |

---

## 3. db_service — Flask + SQLite

Source: [`services/db_service/app.py`](../services/db_service/app.py)

Hosts the canonical state. SQLite file lives at `services/db_data/iot_parking.db`
(bind-mounted onto the container's `/data/iot_parking.db` so it survives
`docker compose down` and can be opened by external tools).

### Schema

```sql
CREATE TABLE active_visits (
    id         INTEGER PRIMARY KEY AUTOINCREMENT,
    plate      TEXT,
    confidence REAL,
    entry_ts   TEXT NOT NULL,
    space_id   TEXT
);

CREATE TABLE plate_events (
    id         INTEGER PRIMARY KEY AUTOINCREMENT,
    plate      TEXT,
    confidence REAL,
    entry_ts   TEXT NOT NULL,
    exit_ts    TEXT NOT NULL,
    space_id   TEXT
);

CREATE TABLE space_state (
    space_id   TEXT PRIMARY KEY,
    occupied   INTEGER NOT NULL DEFAULT 0,    -- driven by sensor only
    updated_at TEXT NOT NULL
);

CREATE TABLE space_events (
    id        INTEGER PRIMARY KEY AUTOINCREMENT,
    space_id  TEXT NOT NULL,
    occupied  INTEGER NOT NULL,
    ts        TEXT NOT NULL,
    source    TEXT NOT NULL DEFAULT 'manual'  -- 'sensor' for live updates
);
```

All timestamps are stored as **UTC ISO-8601** with offset (`+00:00`). The
browser converts to local time on display (see DASHBOARD.md).

### Endpoints

| Method  | Path                          | Purpose                                                |
|---------|-------------------------------|--------------------------------------------------------|
| GET     | `/health`                     | Liveness probe                                         |
| GET     | `/plates/active`              | List cars currently in the lot                         |
| GET     | `/plates/history`             | Full `plate_events` log (most recent first)            |
| POST    | `/plates`                     | Body: `{plate, confidence, space_id}`. Creates an active visit. **Does NOT touch `space_state`** (sensor owns that). |
| POST    | `/plates/<id>/exit`           | Moves an active visit to `plate_events`. **Does NOT touch `space_state`.** |
| GET     | `/spaces`                     | Current `space_state` rows                             |
| POST    | `/spaces/<space_id>`          | Sensor-only. Body: `{occupied: <bool>, source: "sensor"}`. Updates `space_state` and appends a `space_events` row on change. |
| GET     | `/spaces/<id>/history`        | `space_events` for one spot                            |
| GET     | `/stats`                      | `{capacity, active, full, free_spaces, ...}` for the UI |

### Authority rule (re-stated)

- `space_state` is **sensor-only**. Plate scans/exits never modify it.
- `active_visits.space_id` is **camera-only**. Sensor updates never modify it.
- `/stats.free_spaces` is the intersection: spots whose sensor says free AND
  no active plate is bound to them.

### Configuration

| Variable           | Default                  | Meaning                                              |
|--------------------|--------------------------|------------------------------------------------------|
| `SQLITE_DB_PATH`   | `/data/iot_parking.db`   | Inside-container path (bind-mounted to host)         |
| `PARKING_SPACES`   | `"A1,A2"`                | Spots seeded on first start                          |
| `DB_PORT`          | `5001`                   | Listener port                                        |

### Debug commands

```bash
make db-shell      # interactive sqlite3 prompt inside the container
make db-print      # pretty-print every row of every table
make db-clean      # truncate everything, re-seed FREE spots
```

---

## 4. pipeline_service — YOLO + EasyOCR

Source: [`services/pipeline_service/app.py`](../services/pipeline_service/app.py)

A pure CV worker. Loads YOLO + EasyOCR **once at startup** and serves
plate detection over HTTP:

| Method  | Path        | Purpose                                                                  |
|---------|-------------|--------------------------------------------------------------------------|
| GET     | `/health`   | Liveness probe                                                           |
| POST    | `/scan`     | Multipart upload, field name `image`. Returns `{plates: [...], count: N}` |

`/scan` is stateless — it never writes to disk and doesn't know about the
DB. The `web_service` is responsible for orchestrating "scan + persist".

`plate_cv/` (a sibling directory at `services/../plate_cv/`) is bind-mounted
into `/plate_cv` so the package import works without baking it into the
image. That lets you iterate on plate-CV code without rebuilding.

---

## 5. web_service — Flask dashboard + thin `/api/*` proxy

Source: [`services/web_service/app.py`](../services/web_service/app.py),
HTML: [`services/web_service/static/index.html`](../services/web_service/static/index.html)

Hosts the user-facing dashboard and proxies every backend call so the
browser only talks to one origin.

### Routes

| Method  | Path                              | Forwarded to / does                                                |
|---------|-----------------------------------|--------------------------------------------------------------------|
| GET     | `/`                               | Serves `static/index.html`                                         |
| GET     | `/style.css` etc.                 | Static files                                                       |
| GET     | `/api/status`                     | `GET db:/stats`                                                    |
| GET     | `/api/spaces`                     | `GET db:/spaces`                                                   |
| GET     | `/api/spaces/<id>/history`        | `GET db:/spaces/<id>/history`                                      |
| GET     | `/api/plates/active`              | `GET db:/plates/active`                                            |
| GET     | `/api/plates/history`             | `GET db:/plates/history`                                           |
| POST    | `/api/plates/<id>/exit`           | `POST db:/plates/<id>/exit`                                        |
| POST    | `/api/scan`                       | Forward image to `pipeline:/scan`, then `POST db:/plates`           |
| GET     | `/api/sensors`                    | `GET mqtt_bridge:/data` (proxy)                                    |

The scan flow is the only non-trivial one:

```
browser ──multipart──▶ web/api/scan ──multipart──▶ pipeline/scan
                              │
                              ▼ on success
                       web ──JSON──▶ db/plates  (active_visits insert)
                              │
                              ▼
                       browser receives {stored: [{plate, confidence, space_id}]}
```

### Gateway publish (on scan success and on plate exit)

The web service is also an MQTT *publisher*. After a successful
`/api/scan`, and after a successful `/api/plates/<id>/exit`, it fires a
fire-and-forget publish via `paho.mqtt.publish.single()`:

```python
publish_gate_event("entry", plate, space_id)   # after a successful scan
publish_gate_event("exit",  plate, space_id)   # after a confirmed exit
```

Topic = `gateway/open`, payload = JSON `{action, plate, space_id, duration_ms}`.
Broker failures are caught and logged but never bubble up — the HTTP
response to the browser succeeds regardless.

### Configuration

| Variable             | Default                       | Meaning                                |
|----------------------|-------------------------------|----------------------------------------|
| `PIPELINE_URL`       | `http://pipeline:5000`        | Where to POST scans                    |
| `DB_URL`             | `http://db:5001`              | Where to query/update plates           |
| `BRIDGE_URL`         | `http://mqtt_bridge:5002`     | Where to query sensor history          |
| `MQTT_BROKER_HOST`   | `mosquitto`                   | Broker for the gateway publish         |
| `MQTT_BROKER_PORT`   | `1883`                        | Broker port                            |
| `GATEWAY_TOPIC`      | `gateway/open`                | Topic for the barrier-pulse event      |
| `GATE_DURATION_MS`   | `5000`                        | Pulse length sent in the payload       |
| `WEB_PORT`           | `8080`                        | Listener port                          |

---

## Compose-level details

### Service order on startup

Compose uses `depends_on` to enforce boot order:

```
mosquitto       (no deps)
db              (no deps)
pipeline        (no deps)
mqtt_bridge     depends_on: mosquitto, db
web             depends_on: pipeline, db, mqtt_bridge
```

This guarantees the bridge has the broker + DB available when it boots, and
the web service can immediately serve requests once it's up.

### Restart policy

Every service uses `restart: unless-stopped`. If a container crashes or the
host reboots, Docker brings it back automatically (without overriding an
explicit `make down`).

### Cleanup

```bash
make dashboard-clean   # nuke DB, ACK, and bridge in-memory state — containers stay up
make clean             # stop + remove containers and locally-built images
make clean-data        # also delete services/db_data/ on disk
```
