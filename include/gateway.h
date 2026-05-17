#ifndef GATEWAY_H
#define GATEWAY_H

/**
 * @brief Run the parking-gateway role.
 *
 * Connects to the local Mosquitto broker, subscribes to `gateway/open`, and
 * pulses GATEWAY_LED_PIN for the duration carried in each MQTT message
 * (simulates a parking barrier raising on car entry / exit).
 *
 * Expected JSON payload:
 *   {"action": "entry"|"exit", "plate": "...", "space_id": "...", "duration_ms": 5000}
 *
 * Missing or invalid `duration_ms` falls back to GATE_OPEN_DURATION_MS.
 */
void gateway_task(void);

#endif // GATEWAY_H
