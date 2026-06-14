#include "app_xiaozhi.h"

#include <string.h>
#include "app_config.h"
#include "app_wifi.h"
#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl_port.h"
#include "ui_data.h"

static const char *TAG = "app_xiaozhi";

static char s_ota_url[128];
static char s_ws_url[160];
static char s_ws_token[96];
static char s_mac[18];
static char s_client_id[40];
static bool s_activating;

static void set_ui_state(xiaozhi_state_t st)
{
    lvgl_port_lock();
    ui_xiaozhi_set_state(st);
    lvgl_port_unlock();
}

static void show_activation(const char *code)
{
    lvgl_port_lock();
    ui_xiaozhi_show_activation(code);
    lvgl_port_unlock();
}

/* POST {ota_url}，解析 websocket.url/token 与 activation.code。
 * 返回 ESP_OK 且 s_activating=false 表示已激活、s_ws_url 可用。 */
static esp_err_t ota_check(void)
{
    char body[256];
    snprintf(body, sizeof(body),
        "{\"mac_address\":\"%s\",\"uuid\":\"%s\","
        "\"application\":{\"name\":\"esp32-weather\",\"version\":\"1.0.0\"},"
        "\"board\":{\"type\":\"esp32-weather\"}}", s_mac, s_client_id);

    char resp[1024]; int rlen = 0;
    esp_http_client_config_t cfg = { .url = s_ota_url, .method = HTTP_METHOD_POST,
                                     .timeout_ms = 8000 };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_http_client_set_header(c, "Device-Id", s_mac);
    esp_http_client_set_header(c, "Client-Id", s_client_id);
    esp_err_t err = esp_http_client_open(c, strlen(body));
    if (err == ESP_OK && esp_http_client_write(c, body, strlen(body)) >= 0) {
        esp_http_client_fetch_headers(c);
        rlen = esp_http_client_read_response(c, resp, sizeof(resp) - 1);
    } else err = ESP_FAIL;
    esp_http_client_cleanup(c);
    if (err != ESP_OK || rlen <= 0) { ESP_LOGW(TAG, "OTA POST failed"); return ESP_FAIL; }
    resp[rlen] = '\0';
    ESP_LOGI(TAG, "OTA resp: %s", resp);

    cJSON *root = cJSON_Parse(resp);
    if (!root) return ESP_FAIL;
    cJSON *ws = cJSON_GetObjectItem(root, "websocket");
    if (ws) {
        cJSON *u = cJSON_GetObjectItem(ws, "url");
        cJSON *t = cJSON_GetObjectItem(ws, "token");
        if (cJSON_IsString(u)) lv_strlcpy(s_ws_url, u->valuestring, sizeof(s_ws_url));
        if (cJSON_IsString(t)) lv_strlcpy(s_ws_token, t->valuestring, sizeof(s_ws_token));
    }
    cJSON *act = cJSON_GetObjectItem(root, "activation");
    if (act) {
        cJSON *code = cJSON_GetObjectItem(act, "code");
        if (cJSON_IsString(code)) { s_activating = true; show_activation(code->valuestring); }
    } else {
        s_activating = false;
    }
    cJSON_Delete(root);
    return s_ws_url[0] ? ESP_OK : ESP_FAIL;
}

/* OTA 任务：未配置→提示；激活中→定时重试直到绑定 */
static void xiaozhi_task(void *arg)
{
    (void)arg;
    while (1) {
        app_config_t cfg;
        app_config_load(&cfg);
        lv_strlcpy(s_ota_url, cfg.xiaozhi_ota_url, sizeof(s_ota_url));
        if (s_ota_url[0] == '\0') {
            set_ui_state(XIAOZHI_STATE_UNCONFIGURED);
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        if (!app_wifi_is_connected()) { vTaskDelay(pdMS_TO_TICKS(2000)); continue; }

        if (ota_check() == ESP_OK && !s_activating) {
            ESP_LOGI(TAG, "activated, ws=%s", s_ws_url);
            set_ui_state(XIAOZHI_STATE_IDLE);
            /* Task 11 起在此连接 WebSocket，本步先停在这里 */
            vTaskDelay(pdMS_TO_TICKS(10000));
        } else {
            vTaskDelay(pdMS_TO_TICKS(5000));  /* 等后台绑定后重试 */
        }
    }
}

void app_xiaozhi_press(void) {}      /* Task 12 实现 */
void app_xiaozhi_release(void) {}

esp_err_t app_xiaozhi_init(void)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_mac, sizeof(s_mac), "%02x:%02x:%02x:%02x:%02x:%02x",
             mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
    app_config_get_client_id(s_client_id, sizeof(s_client_id));
    ESP_LOGI(TAG, "device-id=%s client-id=%s", s_mac, s_client_id);

    xTaskCreate(xiaozhi_task, "xiaozhi", 6144, NULL, 4, NULL);
    return ESP_OK;
}
