#include "app_lightbox.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_http.h"
#include "app_lightbox_home.h"
#include "app_lightbox_lua.h"
#include "app_wifi.h"
#include "bsp_display.h"
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_check.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "http_parser.h"
#include "mbedtls/sha256.h"
#include "mqtt_client.h"
#include "nvs.h"

#define LIGHTBOX_DEFAULT_URL "https://cloud.lighttools.net"
#define LIGHTBOX_BOARD "esp32-weather-s3"
#define LIGHTBOX_NVS "lightbox"
#define BOOTSTRAP_RESPONSE_SIZE 4096
#define MQTT_PAYLOAD_MAX (1024 * 1024)
#define SYNC_BATCH_MAX 50

enum {
    NOTIFY_SETTINGS = 1,
    NOTIFY_READY = 2,
    NOTIFY_DISCONNECTED = 4,
    NOTIFY_AUTH_FAILED = 8,
    NOTIFY_UNBIND = 16,
    NOTIFY_UNBIND_ACK = 32,
    NOTIFY_MESSAGE = 64,
};

typedef struct {
    char base_url[LIGHTBOX_URL_SIZE];
    uint8_t enabled;
} settings_t;

typedef struct {
    int64_t device_id;
    int64_t sync_cursor;
    char base_url[LIGHTBOX_URL_SIZE];
    char broker[LIGHTBOX_URL_SIZE];
    char token[65];
} credentials_t;

typedef struct {
    char *body;
    size_t size;
} mqtt_message_t;

typedef struct {
    credentials_t creds;
    char mac[18];
    char efuse_id[33];
    char ctrl_up[48];
    char ctrl_down[48];
    char sync_down[48];
    char screen_up[48];
    QueueHandle_t pending;
    int ctrl_sub;
    int sync_sub;
    int unbind_ack;
    char *rx;
    size_t rx_len;
    size_t rx_total;
} lightbox_session_t;

static const char *TAG = "app_lightbox";
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static settings_t s_settings = { .base_url = LIGHTBOX_DEFAULT_URL };
static bool s_suspended;
static const char *s_state = "disabled";
static char s_bind_url[LIGHTBOX_URL_SIZE];
static lightbox_session_t s_session;

static esp_err_t save_blob(const char *key, const void *value, size_t size)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(LIGHTBOX_NVS, NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    err = value ? nvs_set_blob(nvs, key, value, size) : nvs_erase_key(nvs, key);
    if (!value && err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    return err;
}

static bool load_blob(const char *key, void *value, size_t size)
{
    size_t len = size;
    nvs_handle_t nvs;
    if (nvs_open(LIGHTBOX_NVS, NVS_READONLY, &nvs) != ESP_OK) return false;
    esp_err_t err = nvs_get_blob(nvs, key, value, &len);
    nvs_close(nvs);
    return err == ESP_OK && len == size;
}

static void set_state(const settings_t *settings, const char *state, const char *bind_url)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (settings->enabled == s_settings.enabled && strcmp(settings->base_url, s_settings.base_url) == 0) {
        s_state = state;
        strlcpy(s_bind_url, bind_url ? bind_url : "", sizeof(s_bind_url));
    }
    xSemaphoreGive(s_lock);
}

static void settings_changed(void)
{
    if (s_task) xTaskNotify(s_task, NOTIFY_SETTINGS, eSetBits);
}

static void wifi_changed(bool connected)
{
    (void)connected;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    settings_changed();
    xSemaphoreGive(s_lock);
}

static bool get_settings(settings_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_settings;
    bool suspended = s_suspended;
    xSemaphoreGive(s_lock);
    return suspended;
}

static bool still_active(const settings_t *settings)
{
    settings_t current;
    return !get_settings(&current) && current.enabled &&
           strcmp(settings->base_url, current.base_url) == 0 && app_wifi_is_connected();
}

static const char *json_string(const cJSON *obj, const char *key)
{
    const char *value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, key));
    return value ? value : "";
}

// cJSON 用 double 存数字。保留协议 ID 和序号的原始十进制文本，避免超过 2^53 时取整。
static cJSON *parse_protocol_json(char *buf, size_t len, size_t cap)
{
    if (memchr(buf, '\0', len)) return NULL;
    unsigned depth = 0;
    for (size_t i = 0; i < len; i++) {
        if (buf[i] == '{' || buf[i] == '[') {
            if (++depth > 24) return NULL;
        } else if (buf[i] == '}' || buf[i] == ']') {
            if (depth == 0) return NULL;
            depth--;
        }
        if (buf[i] != '"') continue;
        size_t first = ++i;
        while (i < len && buf[i] != '"') {
            if (buf[i] == '\\' && i + 1 < len) i++;
            i++;
        }
        size_t key_len = i - first;
        if (!((key_len == 3 && memcmp(buf + first, "seq", 3) == 0) ||
              (key_len == 9 && memcmp(buf + first, "device_id", 9) == 0))) continue;
        size_t start = i + 1;
        while (start < len && strchr(" \t\r\n", buf[start]) && buf[start]) start++;
        if (start >= len || buf[start++] != ':') continue;
        while (start < len && strchr(" \t\r\n", buf[start]) && buf[start]) start++;
        size_t end = start;
        while (end < len && buf[end] >= '0' && buf[end] <= '9') end++;
        if (start == end || end >= len || strchr(" \t\r\n,}", buf[end]) == NULL) continue;
        if (len + 2 >= cap) return NULL;
        memmove(buf + end + 2, buf + end, len - end + 1);
        memmove(buf + start + 1, buf + start, end - start);
        buf[start] = '"';
        buf[end + 1] = '"';
        len += 2;
        i = end + 1;
    }
    return cJSON_ParseWithLengthOpts(buf, len + 1, NULL, true);
}

static int64_t json_id(const cJSON *obj, const char *key)
{
    const char *value = json_string(obj, key);
    if (*value < '1' || *value > '9') return 0;
    char *end;
    errno = 0;
    int64_t id = strtoll(value, &end, 10);
    return errno || *end ? 0 : id;
}

static bool token_valid(const char *token)
{
    size_t len = strlen(token);
    return (len == 64 || len == 32) && strspn(token, "0123456789abcdefABCDEF") == len;
}

static bool endpoint_valid(const char *url, const char *scheme)
{
    size_t prefix = strlen(scheme);
    if (strncmp(url, scheme, prefix) != 0 || !url[prefix]) return false;
    struct http_parser_url parsed = {0};
    unsigned allowed = (1U << UF_SCHEMA) | (1U << UF_HOST) | (1U << UF_PORT);
    return http_parser_parse_url(url, strlen(url), 0, &parsed) == 0 &&
           (parsed.field_set & (1U << UF_HOST)) && !(parsed.field_set & ~allowed) &&
           (!(parsed.field_set & (1U << UF_PORT)) || parsed.port > 0);
}

static bool creds_valid(const credentials_t *creds, const char *base)
{
    return creds->device_id > 0 && creds->sync_cursor >= 0 &&
           memchr(creds->base_url, 0, sizeof(creds->base_url)) && strcmp(creds->base_url, base) == 0 &&
           memchr(creds->token, 0, sizeof(creds->token)) && token_valid(creds->token) &&
           memchr(creds->broker, 0, sizeof(creds->broker)) &&
           (endpoint_valid(creds->broker, "mqtts://") || endpoint_valid(creds->broker, "mqtt://"));
}

static const char *firmware_version(void)
{
    const char *version = esp_app_get_description()->version;
    unsigned major, minor, patch;
    if (strspn(version, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.+-") == strlen(version) &&
        sscanf(version, "%u.%u.%u", &major, &minor, &patch) == 3) return version;
    return "0.0.0";
}

// 返回 0 表示凭据就绪，其余情况返回下次 bootstrap 前的最短等待秒数。
static unsigned bootstrap(const settings_t *settings, lightbox_session_t *session, unsigned delay)
{
    char url[LIGHTBOX_URL_SIZE + sizeof("/api/bootstrap")];
    char body[384];
    snprintf(url, sizeof(url), "%s/api/bootstrap", settings->base_url);
    snprintf(body, sizeof(body), "{\"mac\":\"%s\",\"efuse_id\":\"%s\",\"board\":\"%s\","
             "\"version\":\"%s\",\"capabilities\":{\"screen_w\":%d,\"screen_h\":%d,\"screen_bpp\":16,\"keys\":[],\"touch\":1}}",
             session->mac, session->efuse_id, LIGHTBOX_BOARD, firmware_version(), BSP_LCD_H_RES, BSP_LCD_V_RES);
    char *reply = heap_caps_malloc(BOOTSTRAP_RESPONSE_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!reply) return delay;
    size_t len;
    int status;
    esp_err_t err = app_http_fetch_ex(url, true, NULL, NULL, body,
                                     reply, BOOTSTRAP_RESPONSE_SIZE, &len, &status);
    cJSON *obj = err == ESP_OK ? parse_protocol_json(reply, len, BOOTSTRAP_RESPONSE_SIZE) : NULL;
    free(reply);

    const char *state = json_string(obj, "status");
    int64_t id = json_id(obj, "device_id");
    if (id > 0 && strcmp(state, "unbound") == 0) {
        const cJSON *bind = cJSON_GetObjectItemCaseSensitive(obj, "bind");
        const char *link = json_string(bind, "url");
        if (strncmp(link, "https://", 8) == 0 && strlen(link) < sizeof(s_bind_url)) {
            err = session->creds.device_id > 0 ? save_blob("credentials", NULL, 0) : ESP_OK;
            if (err == ESP_OK) {
                lightbox_home_forget();
                memset(&session->creds, 0, sizeof(session->creds));
                set_state(settings, "unbound", link);
                cJSON_Delete(obj);
                return 6; // 每分钟每台设备最多 12 次注册请求。
            }
        }
    } else if (id > 0 && strcmp(state, "bound") == 0) {
        const cJSON *mqtt = cJSON_GetObjectItemCaseSensitive(obj, "mqtt");
        const char *broker = json_string(mqtt, "broker");
        const char *token = json_string(mqtt, "password");
        credentials_t next = { .device_id = id };
        if (session->creds.device_id == id && strcmp(session->creds.base_url, settings->base_url) == 0) {
            next.sync_cursor = session->creds.sync_cursor;
        }
        if (strcmp(json_string(mqtt, "username"), session->mac) == 0 &&
            strlcpy(next.broker, broker, sizeof(next.broker)) < sizeof(next.broker) &&
            strlcpy(next.token, token, sizeof(next.token)) < sizeof(next.token)) {
            strlcpy(next.base_url, settings->base_url, sizeof(next.base_url));
            if (creds_valid(&next, settings->base_url) && save_blob("credentials", &next, sizeof(next)) == ESP_OK) {
                session->creds = next;
                cJSON_Delete(obj);
                return 0;
            }
        }
    }
    cJSON_Delete(obj);
    set_state(settings, "bootstrap_error", NULL);
    ESP_LOGW(TAG, "bootstrap failed (HTTP %d)", status);
    if (status == 429) return 60;
    if (status == 400 || status == 401 || status == 403 || status == 409) return 300;
    return delay;
}

static int publish(lightbox_session_t *session, esp_mqtt_client_handle_t client, const char *data)
{
    return esp_mqtt_client_enqueue(client, session->ctrl_up, data, 0, 1, 0, true);
}

static bool send_hello(lightbox_session_t *session, esp_mqtt_client_handle_t client)
{
    char payload[160];
    snprintf(payload, sizeof(payload), "{\"type\":\"hello\",\"data\":{\"firmware_version\":\"%s\"}}", firmware_version());
    if (publish(session, client, payload) < 0) return false;
    snprintf(payload, sizeof(payload), "{\"type\":\"sync.hello\",\"data\":{\"sync_cursor\":%" PRId64 "}}", session->creds.sync_cursor);
    return publish(session, client, payload) >= 0;
}

static bool discard_sync_item(const char *type)
{
    static const char *const known[] = {
        "ota", "msg.push", "power.set", "power.config",
        "todos", "notes", "alarms", "recordings", "weather",
    };
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (strcmp(type, known[i]) == 0) return true;
    }
    return false;
}

static uint32_t handle_patch(lightbox_session_t *session, const lightbox_link_t *link, const cJSON *data)
{
    char ack[64 + SYNC_BATCH_MAX * 21] = "{\"type\":\"sync.ack\",\"data\":{\"seqs\":[";
    size_t start = strlen(ack);
    size_t used = start;
    int64_t cursor = session->creds.sync_cursor;
    bool unbind = false;
    bool retry = false;
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(data, "items");
    const cJSON *item;
    if (!cJSON_IsArray(items) || cJSON_GetArraySize(items) > SYNC_BATCH_MAX) return 0;
    cJSON_ArrayForEach(item, items) {
        int64_t seq = json_id(item, "seq");
        const char *type = json_string(item, "type");
        if (seq <= 0) continue;
        const cJSON *payload = cJSON_GetObjectItemCaseSensitive(item, "payload");
        if (strcmp(type, "unbind") == 0) unbind = true;
        else if (strcmp(type, "screenshot.request") == 0) {
            lightbox_home_direct(link, "screen.keyframe", NULL);
        } else if (!discard_sync_item(type)) {
            if (strcmp(type, "app.install") != 0 && strcmp(type, "app.push") != 0 &&
                strcmp(type, "app.uninstall") != 0 && strcmp(type, "home.set") != 0) continue;
            if (!lightbox_home_event(link, type, payload)) {
                retry = true;
                continue;
            }
        }
        used += snprintf(ack + used, sizeof(ack) - used, "%s%" PRId64, used == start ? "" : ",", seq);
        if (seq > cursor) cursor = seq;
        if (unbind) break;
    }
    if (used == start) return retry ? NOTIFY_DISCONNECTED : 0;
    strcpy(ack + used, "]}}");
    if (!unbind && cursor != session->creds.sync_cursor) {
        int64_t previous = session->creds.sync_cursor;
        session->creds.sync_cursor = cursor;
        if (save_blob("credentials", &session->creds, sizeof(session->creds)) != ESP_OK) {
            session->creds.sync_cursor = previous;
            return NOTIFY_DISCONNECTED;
        }
    }
    int msg_id = publish(session, link->mqtt, ack);
    if (unbind) {
        session->unbind_ack = msg_id;
        return NOTIFY_UNBIND;
    }
    return msg_id < 0 || retry ? NOTIFY_DISCONNECTED : 0;
}

static void reset_rx(lightbox_session_t *session)
{
    free(session->rx);
    session->rx = NULL;
    session->rx_len = 0;
    session->rx_total = 0;
}

static void receive_message(lightbox_session_t *session, esp_mqtt_event_handle_t event)
{
    if (event->topic) {
        reset_rx(session);
        if (event->total_data_len <= 0 || event->total_data_len > MQTT_PAYLOAD_MAX) return;
        session->rx_total = event->total_data_len;
        session->rx = heap_caps_malloc(session->rx_total + 2 * SYNC_BATCH_MAX + 3,
                                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (!session->rx || event->current_data_offset < 0 || (size_t)event->current_data_offset != session->rx_len ||
        event->data_len < 0 || (size_t)event->data_len > session->rx_total - session->rx_len) {
        reset_rx(session);
        return;
    }
    if (!event->data_len) return;
    memcpy(session->rx + session->rx_len, event->data, event->data_len);
    session->rx_len += event->data_len;
    if (session->rx_len != session->rx_total) return;
    session->rx[session->rx_len] = '\0';

    mqtt_message_t message = { .body = session->rx, .size = session->rx_len };
    if (xQueueSend(session->pending, &message, 0) != pdTRUE) {
        reset_rx(session);
        xTaskNotify(s_task, NOTIFY_DISCONNECTED, eSetBits);
        return;
    }
    session->rx = NULL;
    reset_rx(session);
    xTaskNotify(s_task, NOTIFY_MESSAGE, eSetBits);
}

static uint32_t process_message(lightbox_session_t *session, const lightbox_link_t *link, mqtt_message_t *message)
{
    cJSON *msg = parse_protocol_json(message->body, message->size, message->size + 2 * SYNC_BATCH_MAX + 3);
    free(message->body);
    const char *type = json_string(msg, "type");
    const cJSON *data = cJSON_GetObjectItemCaseSensitive(msg, "data");
    uint32_t flags = 0;
    if (strcmp(type, "hello") == 0) {
        flags = strcmp(json_string(data, "status"), "ok") == 0 && json_id(data, "device_id") == session->creds.device_id
                ? NOTIFY_READY : NOTIFY_DISCONNECTED;
    } else if (strcmp(type, "sync.patch") == 0) {
        flags = handle_patch(session, link, data);
    } else if (strcmp(type, "sync.plan") == 0) {
        ESP_LOGI(TAG, "sync plan received");
    } else if (strcmp(type, "ping") == 0) {
        publish(session, link->mqtt, "{\"type\":\"pong\"}");
    } else {
        lightbox_home_direct(link, type, data);
    }
    cJSON_Delete(msg);
    return flags;
}

static void mqtt_event(void *arg, esp_event_base_t base, int32_t event_id, void *data)
{
    (void)base;
    lightbox_session_t *session = arg;
    esp_mqtt_event_handle_t event = data;
    uint32_t flags = 0;
    switch (event_id) {
    case MQTT_EVENT_CONNECTED:
        session->sync_sub = esp_mqtt_client_subscribe(event->client, session->sync_down, 1);
        session->ctrl_sub = esp_mqtt_client_subscribe(event->client, session->ctrl_down, 1);
        if (session->sync_sub < 0 || session->ctrl_sub < 0) flags = NOTIFY_DISCONNECTED;
        break;
    case MQTT_EVENT_SUBSCRIBED:
        if (event->msg_id != session->sync_sub && event->msg_id != session->ctrl_sub) break;
        if (event->error_handle->error_type == MQTT_ERROR_TYPE_SUBSCRIBE_FAILED) {
            flags = NOTIFY_DISCONNECTED;
            break;
        }
        if (event->msg_id == session->sync_sub) session->sync_sub = -1;
        if (event->msg_id == session->ctrl_sub) session->ctrl_sub = -1;
        if (session->sync_sub < 0 && session->ctrl_sub < 0 && !send_hello(session, event->client)) flags = NOTIFY_DISCONNECTED;
        break;
    case MQTT_EVENT_ERROR:
        if (event->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED &&
            (event->error_handle->connect_return_code == MQTT_CONNECTION_REFUSE_BAD_USERNAME ||
             event->error_handle->connect_return_code == MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED)) {
            flags = NOTIFY_AUTH_FAILED;
        }
        break;
    case MQTT_EVENT_DISCONNECTED:
        flags = NOTIFY_DISCONNECTED;
        break;
    case MQTT_EVENT_DATA:
        receive_message(session, event);
        break;
    case MQTT_EVENT_PUBLISHED:
        if (event->msg_id == session->unbind_ack) flags = NOTIFY_UNBIND_ACK;
        break;
    default:
        break;
    }
    if (flags) xTaskNotify(s_task, flags, eSetBits);
}

static uint32_t mqtt_run(const settings_t *settings, lightbox_session_t *session)
{
    const bool tls = strncmp(session->creds.broker, "mqtts://", 8) == 0;
    const esp_mqtt_client_config_t config = {
        .broker.address.uri = session->creds.broker,
        .broker.verification.crt_bundle_attach = tls ? esp_crt_bundle_attach : NULL,
        .credentials.username = session->mac,
        .credentials.client_id = session->mac,
        .credentials.authentication.password = session->creds.token,
        .session.keepalive = 60,
        .network.disable_auto_reconnect = true,
        .network.timeout_ms = 10000,
        .buffer.size = 8192,
        .buffer.out_size = 2048,
    };
    session->pending = xQueueCreate(6, sizeof(mqtt_message_t));
    if (!session->pending) return NOTIFY_DISCONNECTED;
    esp_mqtt_client_handle_t client = esp_mqtt_client_init(&config);
    if (!client) {
        vQueueDelete(session->pending);
        return NOTIFY_DISCONNECTED;
    }
    const lightbox_link_t link = {
        .mqtt = client,
        .up_topic = session->ctrl_up,
        .screen_topic = session->screen_up,
        .base_url = settings->base_url,
        .token = session->creds.token,
        .device_id = session->creds.device_id,
    };
    set_state(settings, "connecting", NULL);
    uint32_t result = 0;
    bool online = false;
    session->unbind_ack = -1;
    mqtt_message_t message;
    if (esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_event, session) == ESP_OK &&
        esp_mqtt_client_start(client) == ESP_OK) {
        int64_t deadline = esp_timer_get_time() + 25000000;
        while (still_active(settings)) {
            uint32_t flags = 0;
            xTaskNotifyWait(0, UINT32_MAX, &flags, pdMS_TO_TICKS(100));
            if (flags & (NOTIFY_DISCONNECTED | NOTIFY_AUTH_FAILED)) {
                result |= flags;
                break;
            }
            while (still_active(settings) && xQueueReceive(session->pending, &message, 0) == pdTRUE) {
                flags |= process_message(session, &link, &message);
                if (flags & NOTIFY_READY && !online) {
                    online = true;
                    set_state(settings, "online", NULL);
                    lightbox_home_connected(&link);
                }
                if (flags & (NOTIFY_DISCONNECTED | NOTIFY_UNBIND)) break;
            }
            result |= flags;
            if (flags & NOTIFY_UNBIND) {
                int64_t ack_deadline = esp_timer_get_time() + 1000000;
                while (!(flags & (NOTIFY_DISCONNECTED | NOTIFY_UNBIND_ACK)) && esp_timer_get_time() < ack_deadline) {
                    xTaskNotifyWait(0, UINT32_MAX, &flags, pdMS_TO_TICKS(100));
                }
                break;
            }
            if (flags & NOTIFY_DISCONNECTED || (!online && esp_timer_get_time() >= deadline)) break;
            if (online) lightbox_home_tick(&link);
        }
    }
    esp_mqtt_client_destroy(client);
    while (xQueueReceive(session->pending, &message, 0) == pdTRUE) free(message.body);
    vQueueDelete(session->pending);
    reset_rx(session);
    lightbox_home_disconnected();
    return result;
}

static unsigned backoff_seconds(unsigned attempt)
{
    unsigned delay = 5U << (attempt > 5 ? 5 : attempt);
    return delay - delay / 4 + esp_random() % (delay / 4 + 1);
}

static void lightbox_task(void *arg)
{
    lightbox_session_t *session = arg;
    settings_t settings;
    char active_base[LIGHTBOX_URL_SIZE] = "";
    unsigned retry = 0;
    unsigned auth_failures = 0;
    bool refresh_credentials = false;
    for (;;) {
        // 重新读取实际状态，通知只用于打断等待。
        xTaskNotifyWait(0, UINT32_MAX, NULL, 0);
        bool suspended = get_settings(&settings);
        if (settings.enabled && strcmp(settings.base_url, active_base) != 0) {
            strlcpy(active_base, settings.base_url, sizeof(active_base));
            memset(&session->creds, 0, sizeof(session->creds));
            if (!load_blob("credentials", &session->creds, sizeof(session->creds)) ||
                !creds_valid(&session->creds, settings.base_url)) memset(&session->creds, 0, sizeof(session->creds));
            refresh_credentials = false;
            retry = auth_failures = 0;
            lightbox_home_select(active_base, session->creds.device_id);
        }
        if (!settings.enabled || suspended || !app_wifi_is_connected()) {
            if (!settings.enabled) {
                active_base[0] = 0;
                lightbox_home_select("", 0);
            }
            set_state(&settings, !settings.enabled ? "disabled" : suspended ? "suspended" : "waiting_wifi", NULL);
            xTaskNotifyWait(0, UINT32_MAX, NULL, portMAX_DELAY);
            continue;
        }
        unsigned delay = 0;
        if (refresh_credentials || !creds_valid(&session->creds, settings.base_url)) {
            delay = bootstrap(&settings, session, backoff_seconds(retry++));
            if (!delay) {
                refresh_credentials = false;
                retry = auth_failures = 0;
            }
        }
        if (!delay && still_active(&settings)) {
            lightbox_home_select(settings.base_url, session->creds.device_id);
            uint32_t result = mqtt_run(&settings, session);
            if (result & NOTIFY_READY) retry = auth_failures = 0;
            if (result & NOTIFY_UNBIND) {
                lightbox_home_forget();
                if (save_blob("credentials", NULL, 0) != ESP_OK) ESP_LOGW(TAG, "could not clear unbound credentials");
                memset(&session->creds, 0, sizeof(session->creds));
                refresh_credentials = true;
            } else if (result & NOTIFY_AUTH_FAILED) {
                if (++auth_failures >= 3) refresh_credentials = true;
            } else {
                auth_failures = 0;
            }
            set_state(&settings, "retrying", NULL);
            delay = backoff_seconds(retry++);
        }
        if (delay && still_active(&settings)) xTaskNotifyWait(0, UINT32_MAX, NULL, pdMS_TO_TICKS(delay * 1000));
    }
}

static esp_err_t start_task(void)
{
    if (s_task) return ESP_OK;
    return xTaskCreate(lightbox_task, "lightbox", 6144, &s_session, 3, &s_task) == pdPASS
           ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t app_lightbox_init(void)
{
    uint8_t mac[6];
    ESP_RETURN_ON_ERROR(esp_efuse_mac_get_default(mac), TAG, "cannot read factory MAC");
    uint8_t digest[32];
    if (mbedtls_sha256(mac, sizeof(mac), digest, 0) != 0) return ESP_FAIL;
    snprintf(s_session.mac, sizeof(s_session.mac), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    for (size_t i = 0; i < 16; i++) snprintf(s_session.efuse_id + i * 2, 3, "%02x", digest[i]);
    snprintf(s_session.ctrl_up, sizeof(s_session.ctrl_up), "lightbox/%s/ctrl/up", s_session.mac);
    snprintf(s_session.ctrl_down, sizeof(s_session.ctrl_down), "lightbox/%s/ctrl/down", s_session.mac);
    snprintf(s_session.sync_down, sizeof(s_session.sync_down), "lightbox/%s/sync/down", s_session.mac);
    snprintf(s_session.screen_up, sizeof(s_session.screen_up), "lightbox/%s/screen/up", s_session.mac);

    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;
    settings_t saved;
    if (load_blob("settings", &saved, sizeof(saved)) && memchr(saved.base_url, 0, sizeof(saved.base_url)) &&
        endpoint_valid(saved.base_url, "https://")) s_settings = saved;
    app_wifi_register_observer(wifi_changed);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = s_settings.enabled ? start_task() : ESP_OK;
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t app_lightbox_configure(bool enabled, const char *base_url)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    if (!base_url) return ESP_ERR_INVALID_ARG;
    settings_t settings = { .enabled = enabled };
    size_t len = strlen(base_url);
    if (len && base_url[len - 1] == '/') len--;
    if (!len || len >= sizeof(settings.base_url)) return ESP_ERR_INVALID_ARG;
    memcpy(settings.base_url, base_url, len);
    if (!endpoint_valid(settings.base_url, "https://")) return ESP_ERR_INVALID_ARG;

    if (enabled) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        esp_err_t err = start_task();
        xSemaphoreGive(s_lock);
        if (err != ESP_OK) return err;
    }
    esp_err_t err = save_blob("settings", &settings, sizeof(settings));
    if (err != ESP_OK) return err;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_settings.enabled != settings.enabled || strcmp(s_settings.base_url, settings.base_url) != 0) {
        s_bind_url[0] = '\0';
        s_state = enabled ? "connecting" : "disabled";
    }
    s_settings = settings;
    settings_changed();
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

esp_err_t app_lightbox_get_status(app_lightbox_status_t *out)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    out->enabled = s_settings.enabled;
    strlcpy(out->base_url, s_settings.base_url, sizeof(out->base_url));
    out->state = s_state;
    strlcpy(out->mac, s_session.mac, sizeof(out->mac));
    strlcpy(out->bind_url, s_bind_url, sizeof(out->bind_url));
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

void app_lightbox_set_suspended(bool suspended)
{
    if (!s_lock) return;
    lightbox_lua_set_paused(suspended);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_suspended = suspended;
    settings_changed();
    xSemaphoreGive(s_lock);
}
