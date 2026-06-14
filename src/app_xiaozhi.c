#include "app_xiaozhi.h"

#include <string.h>
#include "app_config.h"
#include "app_wifi.h"
#include "app_opus.h"
#include "app_time.h"
#include "bsp_audio.h"
#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_websocket_client.h"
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
static esp_websocket_client_handle_t s_ws;
static int s_spk_rate = 24000;
static volatile bool s_ws_ready;
static TaskHandle_t s_mic_task;
static volatile bool s_recording;

static xiaozhi_state_t s_state = XIAOZHI_STATE_IDLE;

static void set_ui_state(xiaozhi_state_t st)
{
    s_state = st;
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

static void ui_append(xiaozhi_message_role_t role, const char *text)
{
    char hhmm[8] = "";
    app_time_now_hhmm(hhmm, sizeof(hhmm));
    lvgl_port_lock();
    ui_xiaozhi_append_message(role, text, hhmm);
    lvgl_port_unlock();
}

static void handle_text_json(const char *data, int len)
{
    cJSON *root = cJSON_ParseWithLength(data, len);
    if (!root) return;
    const cJSON *type = cJSON_GetObjectItem(root, "type");
    if (cJSON_IsString(type)) {
        if (strcmp(type->valuestring, "hello") == 0) {
            const cJSON *ap = cJSON_GetObjectItem(root, "audio_params");
            const cJSON *sr = ap ? cJSON_GetObjectItem(ap, "sample_rate") : NULL;
            if (cJSON_IsNumber(sr)) s_spk_rate = sr->valueint;
            app_opus_decoder_reset(s_spk_rate);
            s_ws_ready = true;
        } else if (strcmp(type->valuestring, "stt") == 0) {
            const cJSON *t = cJSON_GetObjectItem(root, "text");
            if (cJSON_IsString(t)) ui_append(XIAOZHI_MSG_USER, t->valuestring);
        } else if (strcmp(type->valuestring, "tts") == 0) {
            const cJSON *st = cJSON_GetObjectItem(root, "state");
            const cJSON *t = cJSON_GetObjectItem(root, "text");
            if (cJSON_IsString(st)) {
                if (strcmp(st->valuestring, "start") == 0) {
                    bsp_audio_spk_start(s_spk_rate);
                    set_ui_state(XIAOZHI_STATE_SPEAKING);
                } else if (strcmp(st->valuestring, "sentence_start") == 0 && cJSON_IsString(t)) {
                    ui_append(XIAOZHI_MSG_ASSISTANT, t->valuestring);
                } else if (strcmp(st->valuestring, "stop") == 0) {
                    bsp_audio_spk_stop();
                    set_ui_state(XIAOZHI_STATE_IDLE);
                }
            }
        }
    }
    cJSON_Delete(root);
}

static void handle_bin_opus(const uint8_t *data, int len)
{
    /* 60ms 帧最大样本数：48kHz 时 = 2880，覆盖服务器各采样率，避免静默丢帧 */
    static int16_t pcm[2880];
    int n = app_opus_decode(data, len, pcm, sizeof(pcm) / sizeof(pcm[0]));
    if (n > 0) bsp_audio_spk_write(pcm, n);
    else if (n < 0) ESP_LOGW(TAG, "opus decode failed: %d (len=%d rate=%d)", n, len, s_spk_rate);
}

static void ws_event_cb(void *arg, esp_event_base_t base, int32_t id, void *event_data)
{
    (void)arg;
    (void)base;
    esp_websocket_event_data_t *d = event_data;
    switch (id) {
        case WEBSOCKET_EVENT_CONNECTED: {
            const char *hello =
                "{\"type\":\"hello\",\"version\":1,\"transport\":\"websocket\","
                "\"audio_params\":{\"format\":\"opus\",\"sample_rate\":16000,"
                "\"channels\":1,\"frame_duration\":60}}";
            esp_websocket_client_send_text(s_ws, hello, strlen(hello), portMAX_DELAY);
            break;
        }
        case WEBSOCKET_EVENT_DATA:
            if (d->op_code == 0x01 && d->data_len > 0)        /* text */
                handle_text_json(d->data_ptr, d->data_len);
            else if (d->op_code == 0x02 && d->data_len > 0)   /* binary */
                handle_bin_opus((const uint8_t *)d->data_ptr, d->data_len);
            break;
        case WEBSOCKET_EVENT_DISCONNECTED:
        case WEBSOCKET_EVENT_CLOSED:
            s_ws_ready = false;
            break;
        default: break;
    }
}

static esp_err_t ws_connect(void)
{
    if (s_ws) { esp_websocket_client_destroy(s_ws); s_ws = NULL; }
    char headers[256];
    snprintf(headers, sizeof(headers),
        "Authorization: Bearer %s\r\nProtocol-Version: 1\r\n"
        "Device-Id: %s\r\nClient-Id: %s\r\n",
        s_ws_token[0] ? s_ws_token : "test-token", s_mac, s_client_id);
    esp_websocket_client_config_t cfg = {
        .uri = s_ws_url,
        .headers = headers,
        .reconnect_timeout_ms = 3000,
        .network_timeout_ms = 8000,
        .buffer_size = 4096,
    };
    s_ws = esp_websocket_client_init(&cfg);
    if (!s_ws) return ESP_FAIL;
    esp_websocket_register_events(s_ws, WEBSOCKET_EVENT_ANY, ws_event_cb, NULL);
    return esp_websocket_client_start(s_ws);
}

static void send_listen(const char *state)
{
    if (!s_ws) return;
    char m[96];
    snprintf(m, sizeof(m), "{\"type\":\"listen\",\"state\":\"%s\",\"mode\":\"manual\"}", state);
    esp_websocket_client_send_text(s_ws, m, strlen(m), portMAX_DELAY);
}

static void mic_task(void *arg)
{
    (void)arg;
    int16_t pcm[OPUS_ENC_SAMPLES];
    uint8_t enc[512];
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);   /* 等待 press */
        bsp_audio_mic_start();
        send_listen("start");
        while (s_recording) {
            int n = bsp_audio_mic_read(pcm, OPUS_ENC_SAMPLES, 100);
            if (n < OPUS_ENC_SAMPLES) continue;
            int len = app_opus_encode(pcm, enc, sizeof(enc));
            esp_websocket_client_handle_t ws = s_ws;
            if (len > 0 && ws)
                esp_websocket_client_send_bin(ws, (const char *)enc, len, portMAX_DELAY);
        }
        send_listen("stop");
        bsp_audio_mic_stop();
        set_ui_state(XIAOZHI_STATE_THINKING);
    }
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

        /* 已连接：停止 OTA 轮询，仅保活；断线后(s_ws_ready=false)再走下方重连 */
        if (s_ws_ready) { vTaskDelay(pdMS_TO_TICKS(3000)); continue; }

        if (ota_check() == ESP_OK && !s_activating) {
            ESP_LOGI(TAG, "activated, ws=%s", s_ws_url);
            if (!s_recording) ws_connect();   /* 录音中不销毁/重建 s_ws */
            set_ui_state(XIAOZHI_STATE_IDLE);
            vTaskDelay(pdMS_TO_TICKS(3000));
        } else {
            vTaskDelay(pdMS_TO_TICKS(5000));  /* 等后台绑定后重试 */
        }
    }
}

void app_xiaozhi_press(void)
{
    if (!s_ws_ready) return;
    if (s_recording) return;
    /* 仅在播放中按下才打断（barge-in） */
    esp_websocket_client_handle_t ws = s_ws;
    if (s_state == XIAOZHI_STATE_SPEAKING && ws) {
        const char *abort = "{\"type\":\"abort\"}";
        esp_websocket_client_send_text(ws, abort, strlen(abort), portMAX_DELAY);
    }
    s_recording = true;
    set_ui_state(XIAOZHI_STATE_LISTENING);
    if (s_mic_task) xTaskNotifyGive(s_mic_task);
}

void app_xiaozhi_release(void)
{
    s_recording = false;   /* mic_task 循环退出后自动发 stop */
}

static void press_cb(void *u) { (void)u; app_xiaozhi_press(); }
static void release_cb(void *u) { (void)u; app_xiaozhi_release(); }

esp_err_t app_xiaozhi_init(void)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_mac, sizeof(s_mac), "%02x:%02x:%02x:%02x:%02x:%02x",
             mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
    app_config_get_client_id(s_client_id, sizeof(s_client_id));
    ESP_LOGI(TAG, "device-id=%s client-id=%s", s_mac, s_client_id);

    xTaskCreate(mic_task, "xz_mic", 8192, NULL, 5, &s_mic_task);
    lvgl_port_lock();
    ui_xiaozhi_set_press_handler(press_cb, release_cb, NULL);
    ui_xiaozhi_append_message(XIAOZHI_MSG_ASSISTANT, "你好，我是小智，按住说话和我聊天吧。", "");
    lvgl_port_unlock();

    xTaskCreate(xiaozhi_task, "xiaozhi", 6144, NULL, 4, NULL);
    return ESP_OK;
}
