#ifndef WIFI_H
#define WIFI_H

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "freertos/event_groups.h"
#include "esp_mac.h"
#include "user_config.h"

#define WIFI_CONNECTED_BIT BIT0

void wifi_init(void);
void wait_for_wifi_connection(void);

#endif