#ifndef MQTT_CONFIG_H
#define MQTT_CONFIG_H

#include "mqtt_client.h"
#include "user_config.h"

// Local Mosquitto broker — set DOCKER_HOST_IP in user_config.h
#define BROKER_URI          "mqtt://" DOCKER_HOST_IP ":1883"
#define MQTT_CLIENT_ID      "esp32-consumer"

// Topics published by the consumer
#define MQTT_TOPIC_SENSOR1  "sensors/posicion1"
#define MQTT_TOPIC_SENSOR2  "sensors/posicion2"

// ACK published by the web subscriber once the stack handshake is verified
#define MQTT_TOPIC_ACK      "sensors/ack"

#endif
