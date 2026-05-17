#!/bin/bash

HOST=${1:-localhost}

mosquitto_pub -h "$HOST" -t "sensors/posicion1" -m '{"value":0.0,"timestamp":0}' -r
mosquitto_pub -h "$HOST" -t "sensors/posicion2" -m '{"value":0.0,"timestamp":0}' -r

echo "Topics inicializados en $HOST."
