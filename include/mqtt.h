#ifndef MQTT_H
#define MQTT_H

#include <stdbool.h>
#include "mqtt_client.h"
#include "esp_event.h"
#include "esp_log_level.h"
#include "esp_log.h"
#include "nvs_flash.h"

#define MQTT_TAG "mqtt_publisher"

esp_mqtt_client_handle_t mqtt_app_start(void);
void mqtt_publish_task(void *pvParameters);
void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data);

#endif