#include "espnow_config.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>

static const char *TAG = "ESPNOW";
static uint8_t peer_mac_addr[6];
static espnow_recv_cb_t recv_callback = NULL;

// Para sincronización del envío
static SemaphoreHandle_t send_sem = NULL;
static esp_now_send_status_t last_send_status = ESP_NOW_SEND_FAIL;

// Callback interno de ESP-NOW para recepción de datos
static void espnow_recv_cb(const esp_now_recv_info_t *recv_info, const uint8_t *data, int len)
{
    if (len == sizeof(espnow_data_t) && recv_callback != NULL)
    {
        espnow_data_t *received_data = (espnow_data_t *)data;
        recv_callback(recv_info->src_addr, received_data);
    }
    else
    {
        ESP_LOGE(TAG, "Datos recibidos de tamaño incorrecto: %d bytes", len);
    }
}

// Callback interno de ESP-NOW para el envío de datos
static void espnow_send_cb(const wifi_tx_info_t *tx_info, esp_now_send_status_t status)
{
    (void)tx_info;

    // Guardar el estado del envío
    last_send_status = status;

    // Liberar el semáforo si existe (para modo sincrónico)
    if (send_sem != NULL)
    {
        xSemaphoreGive(send_sem);
    }

    if (status == ESP_NOW_SEND_SUCCESS)
    {
        ESP_LOGI(TAG, "✓ Datos enviados correctamente");
    }
    else
    {
        ESP_LOGE(TAG, "✗ Error al enviar datos");
    }
}

esp_err_t espnow_init(void)
{
    // Inicializar ESP-NOW
    esp_err_t ret = esp_now_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Error inicializando ESP-NOW: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "ESP-NOW inicializado correctamente");
    return ESP_OK;
}

esp_err_t espnow_init_producer(const uint8_t *peer_mac)
{
    esp_err_t ret;

    // Inicializar ESP-NOW
    ret = espnow_init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    // Crear semáforo para sincronización de envío
    send_sem = xSemaphoreCreateBinary();
    if (send_sem == NULL)
    {
        ESP_LOGE(TAG, "Error creando semáforo de envío");
        return ESP_FAIL;
    }

    // Registrar callback de envío
    ret = esp_now_register_send_cb(espnow_send_cb);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Error registrando callback de envío: %s", esp_err_to_name(ret));
        vSemaphoreDelete(send_sem);
        return ret;
    }

    // Guardar MAC del peer
    memcpy(peer_mac_addr, peer_mac, 6);

    // Obtener el canal actual del WiFi
    uint8_t primary_channel;
    wifi_second_chan_t second_channel;
    ret = esp_wifi_get_channel(&primary_channel, &second_channel);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Error obteniendo canal WiFi: %s", esp_err_to_name(ret));
        vSemaphoreDelete(send_sem);
        return ret;
    }

    ESP_LOGI(TAG, "Canal WiFi actual: %d", primary_channel);

    // Agregar peer (consumidor) usando el canal actual de WiFi
    esp_now_peer_info_t peer_info = {
        .channel = primary_channel,  // Usar el canal actual de WiFi
        .encrypt = false,
    };
    memcpy(peer_info.peer_addr, peer_mac, 6);

    ESP_LOGI(TAG, "Intentando agregar peer: %02X:%02X:%02X:%02X:%02X:%02X en canal %d",
             peer_mac[0], peer_mac[1], peer_mac[2], peer_mac[3], peer_mac[4], peer_mac[5], primary_channel);

    ret = esp_now_add_peer(&peer_info);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Error agregando peer: %s", esp_err_to_name(ret));
        vSemaphoreDelete(send_sem);
        return ret;
    }

    // Verificar que el peer fue agregado
    bool is_peer_exist = esp_now_is_peer_exist(peer_mac);
    ESP_LOGI(TAG, "✓ Peer agregado correctamente (verificado: %s)", is_peer_exist ? "SI" : "NO");

    ESP_LOGI(TAG, "Productor ESP-NOW configurado. Peer: %02X:%02X:%02X:%02X:%02X:%02X (Canal: %d)",
             peer_mac[0], peer_mac[1], peer_mac[2], peer_mac[3], peer_mac[4], peer_mac[5], primary_channel);

    return ESP_OK;
}

esp_err_t espnow_init_consumer(espnow_recv_cb_t recv_cb)
{
    esp_err_t ret;

    // Inicializar ESP-NOW
    ret = espnow_init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    // Obtener canal WiFi actual
    uint8_t primary_channel;
    wifi_second_chan_t second_channel;
    ret = esp_wifi_get_channel(&primary_channel, &second_channel);
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Consumidor en canal WiFi: %d", primary_channel);
    }

    // Guardar callback de recepción
    recv_callback = recv_cb;

    // Registrar callback de recepción
    ret = esp_now_register_recv_cb(espnow_recv_cb);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Error registrando callback de recepción: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "Consumidor ESP-NOW configurado y esperando datos...");

    return ESP_OK;
}

esp_err_t espnow_send_data(const espnow_data_t *data)
{
    esp_err_t ret = esp_now_send(peer_mac_addr, (const uint8_t *)data, sizeof(espnow_data_t));

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Error enviando datos: %s", esp_err_to_name(ret));
    }

    return ret;
}

esp_err_t espnow_register_recv_cb(espnow_recv_cb_t recv_cb)
{
    recv_callback = recv_cb;
    esp_err_t ret = esp_now_register_recv_cb(espnow_recv_cb);
    if (ret != ESP_OK)
        ESP_LOGE(TAG, "Error registrando callback de recepción: %s", esp_err_to_name(ret));
    return ret;
}

esp_err_t espnow_send_to(const uint8_t *peer_mac, const espnow_data_t *data)
{
    if (!esp_now_is_peer_exist(peer_mac))
    {
        uint8_t primary_channel;
        wifi_second_chan_t second;
        esp_wifi_get_channel(&primary_channel, &second);

        esp_now_peer_info_t peer = {
            .channel = primary_channel,
            .encrypt = false,
        };
        memcpy(peer.peer_addr, peer_mac, 6);
        esp_err_t r = esp_now_add_peer(&peer);
        if (r != ESP_OK)
        {
            ESP_LOGE(TAG, "Error agregando peer dinámico: %s", esp_err_to_name(r));
            return r;
        }
    }
    return esp_now_send(peer_mac, (const uint8_t *)data, sizeof(espnow_data_t));
}

esp_err_t espnow_send_data_sync(const espnow_data_t *data, uint32_t timeout_ms)
{
    if (send_sem == NULL)
    {
        ESP_LOGE(TAG, "Semáforo no inicializado");
        return ESP_FAIL;
    }

    // Verificar que el peer existe antes de enviar
    if (!esp_now_is_peer_exist(peer_mac_addr))
    {
        ESP_LOGE(TAG, "PEER NO EXISTE: %02X:%02X:%02X:%02X:%02X:%02X",
                 peer_mac_addr[0], peer_mac_addr[1], peer_mac_addr[2],
                 peer_mac_addr[3], peer_mac_addr[4], peer_mac_addr[5]);
        return ESP_FAIL;
    }

    // Limpiar cualquier señal pendiente del semáforo
    xSemaphoreTake(send_sem, 0);

    // Enviar los datos
    esp_err_t ret = esp_now_send(peer_mac_addr, (const uint8_t *)data, sizeof(espnow_data_t));

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Error enviando datos: %s", esp_err_to_name(ret));
        return ret;
    }

    // Esperar confirmación del callback con timeout
    if (xSemaphoreTake(send_sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE)
    {
        // El callback se ejecutó, verificar el estado
        if (last_send_status == ESP_NOW_SEND_SUCCESS)
        {
            return ESP_OK;
        }
        else
        {
            return ESP_FAIL;
        }
    }
    else
    {
        // Timeout
        ESP_LOGE(TAG, "Timeout esperando confirmación de envío");
        return ESP_ERR_TIMEOUT;
    }
}
