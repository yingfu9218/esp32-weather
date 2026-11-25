#include "app_lightbox_home.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app_http.h"
#include "app_lightbox_lua.h"
#include "app_xiaozhi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "lvgl_port.h"
#include "mbedtls/sha256.h"
#include "miniz.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "ui.h"

#define SCRIPT_MAX (256U * 1024U)
#define APPDATA_MAX (16U * 1024U)
#define HOME_PARTITION "lb_home"
#define HOME_FORMAT 1
#define STORAGE_NS "lightbox"
#define PREVIEW_TIMEOUT_US (300LL * 1000000)
#define PREVIEW_HEADER 20

typedef struct {
    uint32_t format;
    uint32_t size;
    int slot;
    char key[40];
    char hash[65];
    char version[64];
    char identity_scope[65];
    char script[];
} installation_t;

typedef struct {
    int64_t revision;
    char request_id[65];
    bool clock;
    char identity_scope[65];
} selection_t;

static const char *TAG = "lightbox_home";
static installation_t *s_install;
static selection_t s_selection;
static char s_scope[65];
static char s_key[40];
static bool s_storage;
static bool s_open_pending;
static unsigned s_generation;
static unsigned s_fetch_launch;
static int64_t s_report_after;
static int64_t s_install_request_after;
static unsigned s_operation_no;
static uint32_t s_operation_nonce;
static int s_preview_fps;
static bool s_preview_once;
static int64_t s_preview_expiry;
static int64_t s_preview_after;
static uint16_t s_frame_seq;
static uint8_t *s_preview_buffer;

static const char *get_string(const cJSON *data, const char *name)
{
    const char *value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(data, name));
    return value ? value : "";
}

static int get_slot(const cJSON *data)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(data, "slot_id");
    int slot = cJSON_IsNumber(value) ? value->valueint : 0;
    return slot >= 1 && slot <= 32 ? slot : 0;
}

static int64_t get_revision(const cJSON *data)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(data, "revision");
    if (cJSON_IsString(value)) {
        const char *text = value->valuestring;
        if (*text < '1' || *text > '9') return 0;
        errno = 0;
        char *end;
        int64_t revision = strtoll(text, &end, 10);
        return errno || *end ? 0 : revision;
    }
    double revision = cJSON_IsNumber(value) ? value->valuedouble : 0;
    return revision > 0 && revision < 0x1p53 && (double)(int64_t)revision == revision ? (int64_t)revision : 0;
}

static bool hash_bytes(const void *data, size_t size, char hash[65])
{
    unsigned char digest[32];
    if (mbedtls_sha256(data, size, digest, 0) != 0) return false;
    for (size_t i = 0; i < sizeof(digest); i++) snprintf(hash + 2 * i, 3, "%02x", digest[i]);
    return true;
}

static esp_err_t store(const char *key, const void *data, size_t length)
{
    if (!s_storage) return ESP_ERR_INVALID_STATE;
    nvs_handle_t handle;
    esp_err_t err = nvs_open_from_partition(HOME_PARTITION, STORAGE_NS, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = data ? nvs_set_blob(handle, key, data, length) : nvs_erase_key(handle, key);
    if (!data && err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

static void set_installation(installation_t *install)
{
    installation_t *previous = s_install;
    bool same_slot = previous && install && previous->slot == install->slot;
    s_install = install;
    if (!same_slot) lightbox_lua_set_data(NULL);
    lightbox_lua_set_app_key(install ? install->key : NULL);
    lightbox_lua_set_script(install ? install->script : NULL, install ? install->size : 0);
    free(previous);
    s_report_after = 0;
}

static void load_home(void)
{
    if (!s_storage) return;
    nvs_handle_t handle;
    if (nvs_open_from_partition(HOME_PARTITION, STORAGE_NS, NVS_READONLY, &handle) != ESP_OK) return;
    selection_t selection;
    size_t length = sizeof(selection);
    if (nvs_get_blob(handle, "selection", &selection, &length) == ESP_OK && length == sizeof(selection) &&
        selection.revision > 0 && memchr(selection.request_id, 0, sizeof(selection.request_id)) &&
        memchr(selection.identity_scope, 0, sizeof(selection.identity_scope)) && strcmp(selection.identity_scope, s_scope) == 0) {
        s_selection = selection;
        s_open_pending = true;
    }
    length = 0;
    installation_t *install = NULL;
    if (nvs_get_blob(handle, "script", NULL, &length) == ESP_OK &&
        length > sizeof(*install) && length <= sizeof(*install) + SCRIPT_MAX + 1) {
        install = heap_caps_malloc(length, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (install && (nvs_get_blob(handle, "script", install, &length) != ESP_OK ||
            length <= sizeof(*install) || install->format != HOME_FORMAT || install->size > SCRIPT_MAX ||
            sizeof(*install) + install->size + 1 != length || install->slot < 1 || install->slot > 32 ||
            !memchr(install->key, 0, sizeof(install->key)) || strcmp(install->key, s_key) != 0 ||
            !memchr(install->hash, 0, sizeof(install->hash)) || !memchr(install->version, 0, sizeof(install->version)) ||
            !memchr(install->identity_scope, 0, sizeof(install->identity_scope)) || strcmp(install->identity_scope, s_scope) != 0)) {
            free(install);
            install = NULL;
        }
    }
    nvs_close(handle);
    if (install) set_installation(install);
}

static void enter_selected_home(void)
{
    if (!s_open_pending || (!s_selection.clock && !s_install)) return;
    bool activating, recording, playing;
    app_xiaozhi_wake_status_snapshot(NULL, NULL, &activating, &recording, &playing, NULL);
    if (activating || recording || playing) return;
    s_open_pending = false;
    lvgl_port_lock();
    int page = s_selection.clock ? 2 : 19;
    if (ui_active_page() != page) ui_nav_to_async(page);
    lvgl_port_unlock();
}

void lightbox_home_select(const char *base_url, int64_t device_id)
{
    char scope[65] = "";
    char identity[300];
    if (device_id > 0) {
        int length = snprintf(identity, sizeof(identity), "%s/%" PRId64, base_url, device_id);
        if (length <= 0 || (size_t)length >= sizeof(identity) || !hash_bytes(identity, length, scope)) return;
    }
    if (strcmp(scope, s_scope) == 0) {
        enter_selected_home();
        return;
    }
    if (!s_storage) {
        esp_err_t err = nvs_flash_init_partition(HOME_PARTITION);
        s_storage = err == ESP_OK;
        if (!s_storage) ESP_LOGW(TAG, "script partition unavailable: %s", esp_err_to_name(err));
    }
    set_installation(NULL);
    memset(&s_selection, 0, sizeof(s_selection));
    s_open_pending = false;
    s_install_request_after = 0;
    strlcpy(s_scope, scope, sizeof(s_scope));
    snprintf(s_key, sizeof(s_key), "home-d%" PRId64, device_id);
    if (device_id > 0) load_home();
    enter_selected_home();
}

void lightbox_home_forget(void)
{
    if (!s_scope[0]) return;
    lightbox_home_select("", 0);
    store("script", NULL, 0);
    store("selection", NULL, 0);
}

static bool send(const lightbox_link_t *link, const char *type, cJSON *data)
{
    cJSON *msg = cJSON_CreateObject();
    if (!msg) { cJSON_Delete(data); return false; }
    bool ok = cJSON_AddStringToObject(msg, "type", type) && data && cJSON_AddItemToObject(msg, "data", data);
    if (!ok) cJSON_Delete(data);
    char *json = ok ? cJSON_PrintUnformatted(msg) : NULL;
    bool sent = json && esp_mqtt_client_enqueue(link->mqtt, link->up_topic, json, 0, 1, 0, true) >= 0;
    cJSON_free(json);
    cJSON_Delete(msg);
    return sent;
}

static bool install_ack(const lightbox_link_t *link, int slot, const char *state, const char *version, const char *error)
{
    cJSON *data = cJSON_CreateObject();
    cJSON_AddNumberToObject(data, "slot_id", slot);
    cJSON_AddStringToObject(data, "state", state);
    if (version && *version) cJSON_AddStringToObject(data, "version", version);
    if (error) cJSON_AddStringToObject(data, "msg", error);
    return send(link, "app.install_ack", data);
}

static bool fetch_data(const lightbox_link_t *link, int slot)
{
    cJSON *data = cJSON_CreateObject();
    cJSON_AddNumberToObject(data, "slot_id", slot);
    cJSON_AddStringToObject(data, "have_hash", "");
    return send(link, "app.fetch", data);
}

static bool install_request(const lightbox_link_t *link, int slot)
{
    int64_t now = esp_timer_get_time();
    if (now < s_install_request_after) return true;
    cJSON *data = cJSON_CreateObject();
    cJSON_AddNumberToObject(data, "slot_id", slot);
    if (!send(link, "app.install_req", data)) return false;
    s_install_request_after = now + 60000000;
    return true;
}

static bool install_app(const lightbox_link_t *link, const cJSON *data)
{
    int slot = get_slot(data);
    if (!slot) return true;
    if (strcmp(get_string(data, "app_key"), s_key) != 0 || strcmp(get_string(data, "app_kind"), "lua") != 0) {
        return install_ack(link, slot, "error", NULL, "This device supports its LightBox home Lua app");
    }
    const char *url = get_string(data, "lua_url");
    const char *hash = get_string(data, "lua_hash");
    const char *version = get_string(data, "version");
    const cJSON *size_item = cJSON_GetObjectItemCaseSensitive(data, "size_bytes");
    int size = cJSON_IsNumber(size_item) ? size_item->valueint : 0;
    size_t origin_length = strlen(link->base_url);
    if (size <= 0 || size > SCRIPT_MAX || strlen(version) >= sizeof(s_install->version) ||
        strlen(hash) != 64 || strspn(hash, "0123456789abcdef") != 64 ||
        strlen(url) >= 2048 || strncmp(url, link->base_url, origin_length) != 0 || url[origin_length] != '/') {
        return install_ack(link, slot, "error", NULL, "Invalid LightBox home script metadata or URL origin");
    }
    if (s_install && s_install->slot == slot && strcmp(s_install->hash, hash) == 0) {
        return install_ack(link, slot, "ready", version, NULL);
    }
    if (!s_storage) return install_ack(link, slot, "error", NULL, "LightBox script partition unavailable");
    install_ack(link, slot, "downloading", NULL, NULL);
    size_t bytes = sizeof(installation_t) + size + 1;
    installation_t *next = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!next) return false;
    size_t length = 0;
    int status = 0;
    esp_err_t err = app_http_fetch_device(url, link->token, next->script, size + 1, &length, &status);
    char digest[65];
    if (err != ESP_OK || length != size || !hash_bytes(next->script, length, digest) || strcmp(digest, hash) != 0) {
        free(next);
        if (!status || status == 429 || status >= 500) return false;
        return install_ack(link, slot, "error", NULL, err == ESP_OK ? "LightBox script SHA256 mismatch" : "LightBox script download failed");
    }
    next->format = HOME_FORMAT;
    next->slot = slot;
    next->size = length;
    strlcpy(next->identity_scope, s_scope, sizeof(next->identity_scope));
    strlcpy(next->key, s_key, sizeof(next->key));
    strlcpy(next->hash, hash, sizeof(next->hash));
    strlcpy(next->version, version, sizeof(next->version));
    if (store("script", next, bytes) != ESP_OK) {
        free(next);
        return install_ack(link, slot, "error", NULL, "LightBox script storage write failed");
    }
    set_installation(next);
    s_install_request_after = 0;
    enter_selected_home();
    ESP_LOGI(TAG, "home script ready: slot=%d size=%u", slot, (unsigned)length);
    return install_ack(link, slot, "ready", version, NULL);
}

// 限制 cJSON 的递归深度，云端数据会传到 Lua 任务解析。
static bool bounded_json(const char *json, unsigned limit)
{
    bool quoted = false;
    unsigned depth = 0;
    for (const char *p = json; *p; p++) {
        if (quoted) {
            if (*p == '\\' && p[1]) p++;
            else if (*p == '"') quoted = false;
        } else if (*p == '"') quoted = true;
        else if (*p == '{' || *p == '[') {
            if (++depth > limit) return false;
        } else if (*p == '}' || *p == ']') {
            if (!depth) return false;
            depth--;
        }
    }
    return !depth && !quoted;
}

static bool apply_data(const lightbox_link_t *link, const cJSON *data)
{
    int slot = get_slot(data);
    if (!slot || strcmp(get_string(data, "content_type"), "lua") != 0) return true;
    if (!s_install) return install_request(link, slot);
    if (s_install->slot != slot) return true;
    const char *body = get_string(data, "body");
    if (strlen(body) > APPDATA_MAX || !bounded_json(body, 22)) return true;
    return lightbox_lua_set_data(body);
}

static bool send_home_report(const lightbox_link_t *link, const selection_t *selection, const char *failure)
{
    lightbox_lua_status_t lua;
    lightbox_lua_status(&lua);
    const char *state = "configured";
    if (!failure && selection->clock) {
        lvgl_port_lock();
        if (ui_active_page() == 2) state = "running";
        lvgl_port_unlock();
    } else if (!failure) {
        if (!s_install) failure = "LightBox home script is not installed";
        else if (lua.foreground && lua.error[0]) failure = lua.error;
        else if (lua.foreground && lua.running) state = "running";
    }
    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "request_id", selection->request_id);
    if (selection->clock) cJSON_AddStringToObject(data, "screen", "clock");
    else cJSON_AddStringToObject(data, "app_key", s_key);
    cJSON_AddStringToObject(data, "status", failure ? "failed" : state);
    if (failure) cJSON_AddStringToObject(data, "error", failure);
    else if (!selection->clock && lua.running && s_install) cJSON_AddStringToObject(data, "lua_hash", s_install->hash);
    return send(link, "home.report", data);
}

static bool set_home(const lightbox_link_t *link, const cJSON *data)
{
    const char *screen = get_string(data, "screen"), *app_key = get_string(data, "app_key");
    const char *request = get_string(data, "request_id");
    const cJSON *expiry = cJSON_GetObjectItemCaseSensitive(data, "expires_at");
    const cJSON *open = cJSON_GetObjectItemCaseSensitive(data, "open");
    selection_t selection = { .revision = get_revision(data), .clock = strcmp(screen, "clock") == 0 };
    if (selection.revision <= 0 || !*request || strlen(request) >= sizeof(selection.request_id) ||
        !cJSON_IsBool(open) ||
        (selection.clock ? *app_key != 0 : *screen != 0 || strcmp(app_key, s_key) != 0)) return true;
    if (selection.revision < s_selection.revision) return true;
    if (selection.revision == s_selection.revision) return send_home_report(link, &s_selection, NULL);

    strlcpy(selection.request_id, request, sizeof(selection.request_id));
    strlcpy(selection.identity_scope, s_scope, sizeof(selection.identity_scope));
    time_t now = time(NULL);
    if (now < 1700000000) return false;
    if (!cJSON_IsNumber(expiry) || expiry->valuedouble <= now) return send_home_report(link, &selection, "LightBox home command expired");
    if (!selection.clock && !s_install) return send_home_report(link, &selection, "LightBox home script is not installed");
    if (store("selection", &selection, sizeof(selection)) != ESP_OK) return false;
    s_selection = selection;
    s_open_pending = cJSON_IsTrue(open);
    enter_selected_home();
    s_report_after = 0;
    return true;
}

bool lightbox_home_event(const lightbox_link_t *link, const char *type, const cJSON *data)
{
    if (strcmp(type, "app.install") == 0) return install_app(link, data);
    if (strcmp(type, "app.push") == 0) return apply_data(link, data);
    if (strcmp(type, "home.set") == 0) return set_home(link, data);
    if (strcmp(type, "app.uninstall") == 0) {
        if (!s_install || get_slot(data) != s_install->slot) return true;
        if (store("script", NULL, 0) != ESP_OK) return false;
        set_installation(NULL);
        lvgl_port_lock();
        if (ui_active_page() == 19) ui_nav_to_async(2);
        lvgl_port_unlock();
        return true;
    }
    return false;
}

static void stop_preview(void)
{
    if (s_preview_buffer) lvgl_port_snapshot_enable(false);
    free(s_preview_buffer);
    s_preview_buffer = NULL;
    s_preview_fps = 0;
    s_preview_once = false;
    s_preview_after = 0;
}

static bool start_preview(void)
{
    if (!s_preview_buffer) {
        const size_t compressed_cap = LVGL_SNAPSHOT_SIZE + 256;
        s_preview_buffer = heap_caps_malloc(LVGL_SNAPSHOT_SIZE + PREVIEW_HEADER + compressed_cap,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_preview_buffer) return false;
    }
    lvgl_port_snapshot_enable(true);
    s_preview_after = 0;
    s_preview_expiry = esp_timer_get_time() + PREVIEW_TIMEOUT_US;
    return true;
}

static void write_be16(uint8_t *out, uint16_t value)
{
    out[0] = value >> 8;
    out[1] = value & 255;
}

static void preview_tick(const lightbox_link_t *link, int64_t now)
{
    if (!s_preview_fps && !s_preview_once) return;
    if (now >= s_preview_expiry) { stop_preview(); return; }
    if (now < s_preview_after) return;
    uint16_t screen_id;
    uint8_t *frame = s_preview_buffer + LVGL_SNAPSHOT_SIZE;
    if (!lvgl_port_snapshot_copy(s_preview_buffer, &screen_id)) return;
    memset(frame, 0, PREVIEW_HEADER);
    memcpy(frame, "LBSS\x02\x10", 6);
    write_be16(frame + 6, BSP_LCD_H_RES);
    write_be16(frame + 8, BSP_LCD_V_RES);
    write_be16(frame + 10, LVGL_SNAPSHOT_STRIDE);
    write_be16(frame + 12, screen_id);
    write_be16(frame + 14, ++s_frame_seq);
    size_t len = tdefl_compress_mem_to_mem(frame + PREVIEW_HEADER, LVGL_SNAPSHOT_SIZE + 256,
                                           s_preview_buffer, LVGL_SNAPSHOT_SIZE,
                                           TDEFL_WRITE_ZLIB_HEADER | 1);
    if (len) esp_mqtt_client_publish(link->mqtt, link->screen_topic, (const char *)frame, len + PREVIEW_HEADER, 0, 0);
    if (s_preview_fps) {
        s_preview_once = false;
        s_preview_after = now + 1000000 / s_preview_fps;
    } else stop_preview();
}

static int get_coordinate(const cJSON *data, const char *name, int maximum)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(data, name);
    return cJSON_IsNumber(value) && value->valueint >= 0 && value->valueint < maximum ? value->valueint : -1;
}

bool lightbox_home_direct(const lightbox_link_t *link, const char *type, const cJSON *data)
{
    if (strcmp(type, "app.push") == 0) return apply_data(link, data);
    if (strcmp(type, "screen.subscribe") == 0) {
        if (start_preview()) {
            const cJSON *fps = cJSON_GetObjectItemCaseSensitive(data, "fps");
            int requested = cJSON_IsNumber(fps) ? fps->valueint : 1;
            s_preview_fps = requested < 1 ? 1 : requested > 4 ? 4 : requested;
            ESP_LOGI(TAG, "screen subscribed: %d fps", s_preview_fps);
        }
        return true;
    }
    if (strcmp(type, "screen.unsubscribe") == 0) { stop_preview(); return true; }
    if (strcmp(type, "screen.keyframe") == 0) {
        if (start_preview()) s_preview_once = true;
        return true;
    }
    if (strcmp(type, "app.open") == 0) {
        int slot = get_slot(data);
        if (s_install && slot == s_install->slot) {
            lvgl_port_lock();
            if (ui_active_page() != 19 && ui_active_page() != 12) ui_nav_to_async(19);
            lvgl_port_unlock();
        } else if (slot) install_request(link, slot);
        return true;
    }
    if (strcmp(type, "button.press") == 0) {
        lightbox_lua_button(get_string(data, "key"), strcmp(get_string(data, "event"), "long_press") == 0);
        return true;
    }
    if (strcmp(type, "touch.inject") == 0) {
        const char *gesture = get_string(data, "gesture");
        int x = get_coordinate(data, "x", BSP_LCD_H_RES), y = get_coordinate(data, "y", BSP_LCD_V_RES);
        int x2 = x, y2 = y, ms = 0;
        if (strcmp(gesture, "swipe") == 0) {
            x2 = get_coordinate(data, "x2", BSP_LCD_H_RES);
            y2 = get_coordinate(data, "y2", BSP_LCD_V_RES);
            ms = 250;
        } else if (strcmp(gesture, "long_press") == 0) ms = 600;
        else if (strcmp(gesture, "tap") != 0) return true;
        const cJSON *duration = cJSON_GetObjectItemCaseSensitive(data, "duration_ms");
        if (cJSON_IsNumber(duration) && duration->valueint > 0 && duration->valueint <= 3000) ms = duration->valueint;
        if (x >= 0 && y >= 0 && x2 >= 0 && y2 >= 0) lightbox_lua_touch(gesture, x, y, x2, y2, ms);
        return true;
    }
    return false;
}

void lightbox_home_connected(const lightbox_link_t *link)
{
    s_report_after = 0;
    s_generation = 0;
    s_fetch_launch = 0;
    s_operation_nonce = esp_random();
    s_operation_no = 0;
    lightbox_home_tick(link);
}

void lightbox_home_disconnected(void)
{
    stop_preview();
}

void lightbox_home_tick(const lightbox_link_t *link)
{
    int64_t now = esp_timer_get_time();
    enter_selected_home();
    lightbox_lua_status_t lua;
    lightbox_lua_status(&lua);
    if (s_install && lua.foreground && lua.launch != s_fetch_launch && fetch_data(link, s_install->slot)) {
        s_fetch_launch = lua.launch;
    }
    if (lua.generation != s_generation) {
        s_generation = lua.generation;
        s_report_after = 0;
        if (lua.foreground && s_install) {
            if (lua.error[0]) {
                cJSON *error = cJSON_CreateObject();
                cJSON_AddNumberToObject(error, "slot_id", s_install->slot);
                cJSON_AddStringToObject(error, "app_key", s_install->key);
                cJSON_AddStringToObject(error, "error", lua.error);
                send(link, "app.lua_error", error);
            }
        }
    }
    if (s_selection.revision > 0 && now >= s_report_after && send_home_report(link, &s_selection, NULL)) {
        s_report_after = now + 60000000;
    }
    char op[65], payload[513];
    if (lightbox_lua_take_op(op, sizeof(op), payload, sizeof(payload)) && bounded_json(payload, 12)) {
        cJSON *obj = cJSON_ParseWithOpts(payload, NULL, true);
        if (cJSON_IsObject(obj)) {
            char id[40];
            snprintf(id, sizeof(id), "home-%08" PRIx32 "-%u", s_operation_nonce, ++s_operation_no);
            cJSON *data = cJSON_CreateObject();
            cJSON_AddStringToObject(data, "op_id", id);
            cJSON_AddStringToObject(data, "op_type", op);
            if (!data || !cJSON_AddItemToObject(data, "payload", obj)) cJSON_Delete(obj);
            send(link, "sync.op", data);
        } else cJSON_Delete(obj);
    }
    preview_tick(link, now);
}
