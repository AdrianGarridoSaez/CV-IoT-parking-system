COMPOSE = docker compose -f services/docker-compose.yaml
HOST   := $(shell ip route get 1.1.1.1 2>/dev/null | awk '{for(i=1;i<=NF;i++) if($$i=="src") print $$(i+1)}')
DB     = services/db_data/iot_parking.db
PIO    = platformio
ENV_P  = esp32_productor
ENV_C  = esp32_consumidor
ENV_G  = esp32_gateway

.DEFAULT_GOAL := help

.PHONY: help \
        build build-producer build-consumer build-gateway \
        upload upload-producer upload-consumer upload-gateway \
        monitor-producer monitor-consumer monitor-gateway \
        up down stack-rebuild restart ps url \
        logs logs-broker logs-bridge logs-pipeline logs-db logs-web \
        mqtt-sub mqtt-ack mqtt-test-s1 mqtt-test-s2 mqtt-gate \
        db-shell db-print db-dump db-clean \
        dashboard-clean clean clean-data

help: ## Show this help
	@echo ""
	@echo "  IoT Smart Parking — unified stack (firmware + edge)"
	@awk 'BEGIN {FS = ":.*##"} \
	     /^##@/                  { printf "\n  \033[1;33m%s\033[0m\n", substr($$0, 5); next } \
	     /^[a-zA-Z0-9_ -]+:.*##/ { printf "    \033[36m%-18s\033[0m %s\n", $$1, $$2 }' \
	     $(MAKEFILE_LIST)
	@echo ""

##@ ESP32 firmware (PlatformIO)

build: build-producer build-consumer build-gateway ## Compile ALL THREE firmwares (producer + consumer + gateway)

build-producer: ## Compile producer firmware
	$(PIO) run --environment $(ENV_P)

build-consumer: ## Compile consumer firmware
	$(PIO) run --environment $(ENV_C)

build-gateway: ## Compile gateway firmware
	$(PIO) run --environment $(ENV_G)

upload: upload-producer upload-consumer upload-gateway ## Flash ALL THREE boards (no monitor — can't watch three serials)

upload-producer: ## Flash producer + open serial monitor (/dev/ttyUSB0)
	$(PIO) run --target upload --target monitor --environment $(ENV_P)

upload-consumer: ## Flash consumer + open serial monitor (/dev/ttyUSB1)
	$(PIO) run --target upload --target monitor --environment $(ENV_C)

upload-gateway: ## Flash gateway + open serial monitor (/dev/ttyUSB2)
	$(PIO) run --target upload --target monitor --environment $(ENV_G)

monitor-producer: ## Open serial monitor on the producer (no flashing)
	$(PIO) device monitor --environment $(ENV_P)

monitor-consumer: ## Open serial monitor on the consumer (no flashing)
	$(PIO) device monitor --environment $(ENV_C)

monitor-gateway: ## Open serial monitor on the gateway (no flashing)
	$(PIO) device monitor --environment $(ENV_G)

##@ Docker stack lifecycle

up: ## Start the whole stack in the background (no rebuild)
	$(COMPOSE) up -d

down: ## Stop and remove all containers
	$(COMPOSE) down

stack-rebuild: ## Rebuild every Docker image and start fresh
	$(COMPOSE) down
	$(COMPOSE) up -d --build

restart: ## Restart all services (no rebuild)
	$(COMPOSE) restart

ps: ## Show container status
	$(COMPOSE) ps

##@ Logs

logs: ## Tail all container logs (default)
	$(COMPOSE) logs -f

logs-broker: ## Tail Mosquitto broker
	$(COMPOSE) logs -f mosquitto

logs-bridge: ## Tail MQTT bridge (sensor → DB + pipeline ACK)
	$(COMPOSE) logs -f mqtt_bridge

logs-pipeline: ## Tail YOLO/EasyOCR pipeline
	$(COMPOSE) logs -f pipeline

logs-db: ## Tail SQLite db service
	$(COMPOSE) logs -f db

logs-web: ## Tail Flask web service
	$(COMPOSE) logs -f web

##@ URLs

url: ## Print all service URLs
	@echo ""
	@echo "  Dashboard (web)   : http://$(HOST):8080"
	@echo "  Pipeline service  : http://$(HOST):5000   (POST /scan, GET /health)"
	@echo "  DB service        : http://$(HOST):5001   (GET /spaces, /plates/active, /plates/history, /stats)"
	@echo "  MQTT broker       : tcp://$(HOST):1883    (ws://$(HOST):9001)"
	@echo "  MQTT bridge data  : http://$(HOST):5002/data   (internal, proxied by web)"
	@echo ""

##@ MQTT debug

mqtt-sub: ## Subscribe to all sensor topics (uses the broker container's client)
	$(COMPOSE) exec mosquitto mosquitto_sub -h localhost -t 'sensors/#' -v

mqtt-ack: ## Manually publish the pipeline ACK (skips the handshake for testing)
	$(COMPOSE) exec mosquitto mosquitto_pub -h localhost -t sensors/ack -m '{"ready":true}' -r
	@echo "✓ ACK published"

mqtt-test-s1: ## Inject a producer test frame on sensors/posicion1 (value=6)
	$(COMPOSE) exec mosquitto mosquitto_pub -h localhost -t sensors/posicion1 \
		-m '{"value":6.00,"below_threshold":false,"timestamp":0}'

mqtt-test-s2: ## Inject a producer test frame on sensors/posicion2 (value=7)
	$(COMPOSE) exec mosquitto mosquitto_pub -h localhost -t sensors/posicion2 \
		-m '{"value":7.00,"below_threshold":false,"timestamp":0}'

mqtt-gate: ## Manually trigger a gateway pulse (entry, plate=TEST, 3 s)
	$(COMPOSE) exec mosquitto mosquitto_pub -h localhost -t gateway/open \
		-m '{"action":"entry","plate":"TEST","space_id":"A1","duration_ms":3000}'
	@echo "✓ Fake gateway/open published"

##@ DB tools

db-shell: ## Open an interactive sqlite3 shell on the DB
	$(COMPOSE) exec db sh -c "apt-get update >/dev/null && apt-get install -y --no-install-recommends sqlite3 >/dev/null; sqlite3 /data/iot_parking.db"

db-print db-dump: ## Print every row of every table to the terminal
	@$(COMPOSE) exec db python -c "import sqlite3; \
c = sqlite3.connect('/data/iot_parking.db'); c.row_factory = sqlite3.Row; \
print('=== active_visits ==='); \
[print(dict(r)) for r in c.execute('SELECT * FROM active_visits ORDER BY entry_ts DESC')] or print('  (empty)'); \
print('\n=== plate_events ==='); \
[print(dict(r)) for r in c.execute('SELECT * FROM plate_events ORDER BY exit_ts DESC')] or print('  (empty)'); \
print('\n=== space_state ==='); \
[print(dict(r)) for r in c.execute('SELECT * FROM space_state ORDER BY space_id')] or print('  (empty)'); \
print('\n=== space_events ==='); \
[print(dict(r)) for r in c.execute('SELECT * FROM space_events ORDER BY ts DESC LIMIT 30')] or print('  (empty)')"

db-clean: ## Truncate all tables in place (containers keep running)
	@echo "About to TRUNCATE all data in $(DB) (containers keep running)."
	@echo "Press Ctrl-C within 3 seconds to abort..."
	@sleep 3
	@$(COMPOSE) exec db python -c "import sqlite3, os; \
from datetime import datetime, timezone; \
now = datetime.now(timezone.utc).isoformat(timespec='seconds'); \
spaces = [s.strip() for s in os.environ.get('PARKING_SPACES', 'A1,A2').split(',') if s.strip()]; \
c = sqlite3.connect('/data/iot_parking.db'); \
c.execute('DELETE FROM active_visits'); \
c.execute('DELETE FROM plate_events');  \
c.execute('DELETE FROM space_events');  \
c.execute('DELETE FROM space_state');   \
[c.execute('INSERT INTO space_state(space_id, occupied, updated_at) VALUES(?,0,?)', (s, now)) for s in spaces]; \
c.commit(); c.close(); \
print(f'Truncated. Re-seeded {len(spaces)} spots: {spaces}.')"

##@ Cleanup

dashboard-clean: ## Reset the whole dashboard: DB tables, sensor history, pipeline ACK
	@echo "Resetting dashboard state…"
	@$(MAKE) -s db-clean
	@echo "Clearing retained sensors/ack on the broker…"
	-@$(COMPOSE) exec mosquitto mosquitto_pub -h localhost -t sensors/ack -r -n >/dev/null 2>&1
	@echo "Restarting mqtt_bridge to clear in-memory sensor history…"
	@$(COMPOSE) restart mqtt_bridge >/dev/null
	@echo "✓ Dashboard reset (refresh the browser)"

clean: ## Stop containers and remove locally-built images
	$(COMPOSE) down --rmi local

clean-data: ## Same as clean, also wipes the SQLite file on disk
	@echo "WARNING: this will permanently delete $(DB)."
	@echo "Press Ctrl-C within 5 seconds to abort..."
	@sleep 5
	$(COMPOSE) down --rmi local -v
	rm -rf services/db_data
