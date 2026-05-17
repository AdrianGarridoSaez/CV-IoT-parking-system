# Dashboard

Single-page HTML/CSS/JS served at `http://<host>:8080/` by the `web_service`
container. No build step — plain ES2020 JavaScript, Chart.js loaded from CDN,
no frameworks. Source: [`services/web_service/static/index.html`](../services/web_service/static/index.html).

## Layout (top to bottom)

```
┌──────────────────────────────────────────────────────────────┐
│  🅿️ IoT Smart Parking                                        │  ← header
│   Edge-computing demo · Web ↔ Pipeline ↔ DB microservices    │
├──────────────────────────────────────────────────────────────┤
│  [Capacity: 2]   [Active cars: 0]                            │  ← stats bar
├──────────────────────────────────────────────────────────────┤
│  Parking Lot Map                                             │
│  Color driven by HC-SR04 sensor (live MQTT)                  │
│   ┌───────────────┐  ┌───────────────┐                       │
│   │  🟢  A1       │  │  🚗  A2       │                       │  ← lot tiles
│   │  (free)       │  │  occupied     │                       │     (sensor-driven)
│   └───────────────┘  └───────────────┘                       │
├──────────────────────────────────────────────────────────────┤
│  New Entry — Plate Detection                                 │
│   Assign to:  ● A1   ○ A2                                    │  ← radio buttons
│   [drag image here]                                          │
│   [Scan plate & park]                                        │
├──────────────────────────────────────────────────────────────┤
│  Active Cars in Lot                                          │
│  Plate ↔ spot binding (independent of sensor)                │
│   ┌─────────┬──────┬──────────┬──────────┬──────────┐        │
│   │ Plate   │ Spot │ Conf.    │ Entry    │ Action   │        │
│   │ 1234ABC │ A2   │ 0.93     │ 19:30:21 │ [Exit]   │        │  ← active visits
│   └─────────┴──────┴──────────┴──────────┴──────────┘        │
├──────────────────────────────────────────────────────────────┤
│  Plate History  (last 10)                                    │
│   …                                                          │
├──────────────────────────────────────────────────────────────┤
│  Sensores en vivo (HC-SR04 → MQTT)                           │
│   [⏳ Verificando handshake del stack...]  or  [✅ Stack...]  │  ← handshake banner
│   [● producer] [● consumer] [● gateway] [● bridge] [● web]   │  ← component badges
│   ┌─────────────┐  ┌─────────────┐                           │
│   │ Sensor 1→A1 │  │ Sensor 2→A2 │                           │  ← sensor cards
│   │  12.3 cm    │  │   8.5 cm    │                           │
│   │ 🅿️ OCUPADO   │  │ 🟢 LIBRE   │                           │
│   └─────────────┘  └─────────────┘                           │
│                                                              │
│   ┌───── line chart (last 50 readings per sensor) ─────┐     │  ← Chart.js
│   │                                                    │     │
│   └────────────────────────────────────────────────────┘     │
└──────────────────────────────────────────────────────────────┘
```

## Refresh cycle

Every visible block polls its own endpoint on its own interval:

| Block               | Endpoint                | Interval                                       |
|---------------------|-------------------------|------------------------------------------------|
| Stats bar           | `/api/status`           | 2 s                                            |
| Parking-lot tiles   | `/api/spaces`           | 3 s                                            |
| Active cars table   | `/api/plates/active`    | 4 s                                            |
| Plate history       | `/api/plates/history?limit=10` | 8 s                                     |
| Sensor section      | `/api/sensors`          | 2 s — matches `SENSOR_PERIOD_MS`               |

The intervals differ to avoid synchronised request bursts. A fetch failure
just returns without throwing; the next tick retries.

## Colour-driving rules

### Parking-lot tile

```js
const occ   = !!sp.occupied;       // ← from /api/spaces (sensor)
const visit = activeBy[id];        // ← from /api/plates/active (camera)

className = occ ? 'occupied' : 'free';      // tile colour
icon      = occ ? '🚗' : '🟢';
plate     = visit ? visit.plate : '';       // always show if a plate is bound
```

So:

- **Sensor says occupied, no plate:** red tile, 🚗, no plate label. Someone parked but the camera hasn't seen them.
- **Sensor says free, plate bound:** green tile, 🟢, plate label visible. Plate was scanned but the car hasn't physically arrived yet (or just left without an Exit click).
- **Sensor says occupied, plate bound:** red tile, 🚗, plate label. Normal expected state.
- **Sensor says free, no plate:** green tile, 🟢, no label. Spot is open and unassigned.

### Sensor card

```js
if (entry.below_threshold === true)  → 'occupied' class (red border + bg)
if (entry.below_threshold === false) → 'free' class (green border + bg)
else                                  → no class (neutral)
```

The displayed value uses `formatValue`:

```js
if (v <= -100)  → "Sin objeto"
otherwise       → v.toFixed(1) + " cm"
```

### Stack-handshake banner

Reads `raw.handshake` from `/api/sensors`:

- `"pending"`  → yellow banner: "⏳ Verificando handshake del stack..."
- `"ok"`       → green banner: "✅ Stack handshake verificado — datos en tiempo real". Fades to opacity 0 after 4 s so it gets out of the way.

### Component badges

Below the banner, one badge per known component (`producer`, `consumer`,
`gateway`, `bridge`, `web`). Driven by `raw.components` from `/api/sensors`:

```js
if (c.online === true)  → green "online" pill
if (c.online === false) → red   "offline" pill (LWT or manual offline publish)
otherwise               → grey  "unknown" pill (no status retained yet)
```

The bridge subscribes to `status/+` and aggregates whatever each component
publishes (retained `{"online": ...}`) plus its own self-publish.
A component that crashes mid-run flips to red within a few seconds thanks
to the MQTT Last Will and Testament configured on its connection.

## Side-effect: gateway barrier

Two UI actions also fire an MQTT message to the **gateway ESP32**, which
flashes its ENTRY or EXIT LED:

| UI action                                 | MQTT publish                                |
|-------------------------------------------|---------------------------------------------|
| Plate scan succeeds → row added           | `gateway/open` with `action="entry"`        |
| Click *Exit* on an active row             | `gateway/open` with `action="exit"`         |

The publish is done by `web_service` after the DB write succeeds (see
[BACKEND.md](BACKEND.md#gateway-publish-on-scan-success-and-on-plate-exit)).
The dashboard itself doesn't show any indicator for the gateway — the
visual feedback is the LED on the physical board.

## Timestamps

The backend stores everything as **UTC ISO-8601** with offset (`2026-05-14T17:30:00+00:00`).
The dashboard's `fmtTs()` parses each string via `new Date(iso)` and uses
`getHours()` / `getMinutes()` to display it in the **browser's local timezone**.
That means the same DB row shows "17:30" to a viewer in London (UTC+0) and
"19:30" to a viewer in Madrid (CEST UTC+2).

The bridge's chart-label timestamps are formatted in the bridge container's
local timezone (controlled by the `TZ` env var, default `Europe/Madrid`).
Override at deploy time: `TZ=America/New_York make stack-rebuild`.

## Tweaking the refresh rate

To make everything faster or slower without touching the JS:

1. Edit `SENSOR_PERIOD_MS` in [`include/user_config.h`](../include/user_config.h).
2. Edit `DASHBOARD_REFRESH_MS` in `services/web_service/static/index.html`
   (top of the `<script>` block) to match.
3. Re-flash the producer: `make upload-producer`.
4. `make stack-rebuild` so the new HTML gets baked into the image.

The two values don't have to match — if the dashboard polls faster than the
producer publishes, you just see the same value for multiple polls. If
slower, the chart still has the full history; only the live cards lag.

## Adding a new card / chart

The pattern in the existing JS:

```js
async function refreshFoo() {
    const r = await api('/api/foo');
    if (!r.ok) return;
    // …render…
}
setInterval(refreshFoo, 5000);
```

`api()` is the wrapper at the top of `<script>` that handles JSON parsing
and never throws. Mirror that for predictability.

## Files

| File                                                                 | Purpose                                          |
|----------------------------------------------------------------------|--------------------------------------------------|
| [`services/web_service/static/index.html`](../services/web_service/static/index.html) | All HTML, inline CSS, inline JS                  |
| [`services/web_service/app.py`](../services/web_service/app.py)      | Flask app + `/api/*` proxies                     |
| [`services/web_service/Dockerfile`](../services/web_service/Dockerfile) | Python 3.11-slim base                            |
