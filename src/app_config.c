#include "app_config.h"

#include <stdbool.h>
#include <string.h>

#include "esp_check.h"
#include "esp_err.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_random.h"
#include <stdio.h>

#define CFG_NS "app_cfg"
#define K_WEB_KEY "web_key"
#define K_REGION "region"
#define K_DOMAIN "claude_dom"
#define K_AGY_DOM "agy_dom"
#define K_CX_DOM "codex_dom"
#define K_CX_USR "codex_usr"
#define K_CX_PWD "codex_pwd"
#define K_CX_TOK "codex_tok"
#define K_HOST_IP "host_ip"
#define K_XZ_OTA  "xz_ota"
#define K_CLIENTID "client_id"
#define K_BRIGHT "bright"
#define K_AUTOBRIGHT "auto_bright"
#define K_VOLUME "volume"
#define K_PS_EN "ps_en"
#define K_XZ_WAKE "xz_wake_en"
#define K_PS_BAT "ps_bat"
#define K_PS_MIN "ps_min"
#define K_SCH_EN "sch_off_en"
#define K_SCH_HM "sch_off_hm"
#define CFG_MAX_OBSERVERS 8

static const char *TAG = "app_config";
static bool s_nvs_ready;
static void (*s_observers[CFG_MAX_OBSERVERS])(void);
static int s_observer_count;

static esp_err_t ensure_nvs(void)
{
    if (s_nvs_ready) return ESP_OK;
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), TAG, "NVS erase failed");
        err = nvs_flash_init();
    }
    if (err == ESP_ERR_INVALID_STATE) err = ESP_OK;  // app_wifi 已初始化
    if (err == ESP_OK) s_nvs_ready = true;
    return err;
}

static void load_str(nvs_handle_t h, const char *key, char *buf, size_t len)
{
    size_t l = len;
    esp_err_t err = nvs_get_str(h, key, buf, &l);
    if (err != ESP_OK) {
        if (err != ESP_ERR_NVS_NOT_FOUND) {
            // INVALID_LENGTH 时 l 被写成存储的实际长度（旧版本留下的超长值）
            ESP_LOGW(TAG, "load '%s' failed: %s (stored=%u, buf=%u)", key, esp_err_to_name(err),
                     (unsigned)l, (unsigned)len);
        }
        buf[0] = '\0';
    }
}

esp_err_t app_config_load(app_config_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");

    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(CFG_NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;  // 还没存过
    if (err != ESP_OK) return err;

    load_str(h, K_WEB_KEY, out->web_key, sizeof(out->web_key));
    load_str(h, K_REGION, out->weather_region, sizeof(out->weather_region));
    load_str(h, K_DOMAIN, out->claude_domain, sizeof(out->claude_domain));
    load_str(h, K_AGY_DOM, out->antigravity_domain, sizeof(out->antigravity_domain));
    load_str(h, K_CX_DOM, out->codex_domain, sizeof(out->codex_domain));
    load_str(h, K_CX_USR, out->codex_user, sizeof(out->codex_user));
    load_str(h, K_CX_PWD, out->codex_pass, sizeof(out->codex_pass));
    load_str(h, K_CX_TOK, out->codex_token, sizeof(out->codex_token));
    load_str(h, K_HOST_IP, out->host_ip, sizeof(out->host_ip));
    load_str(h, K_XZ_OTA, out->xiaozhi_ota_url, sizeof(out->xiaozhi_ota_url));
    nvs_close(h);
    return ESP_OK;
}

static void notify_observers(void)
{
    for (int i = 0; i < s_observer_count; i++) {
        if (s_observers[i]) s_observers[i]();
    }
}

esp_err_t app_config_save(const app_config_t *in)
{
    if (!in) return ESP_ERR_INVALID_ARG;
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");

    nvs_handle_t h = 0;
    ESP_RETURN_ON_ERROR(nvs_open(CFG_NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_str(h, K_REGION, in->weather_region);
    if (err == ESP_OK) err = nvs_set_str(h, K_DOMAIN, in->claude_domain);
    if (err == ESP_OK) err = nvs_set_str(h, K_AGY_DOM, in->antigravity_domain);
    if (err == ESP_OK) err = nvs_set_str(h, K_CX_DOM, in->codex_domain);
    if (err == ESP_OK) err = nvs_set_str(h, K_CX_USR, in->codex_user);
    if (err == ESP_OK) err = nvs_set_str(h, K_CX_PWD, in->codex_pass);
    if (err == ESP_OK) err = nvs_set_str(h, K_CX_TOK, in->codex_token);
    if (err == ESP_OK) err = nvs_set_str(h, K_HOST_IP, in->host_ip);
    if (err == ESP_OK) err = nvs_set_str(h, K_XZ_OTA, in->xiaozhi_ota_url);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "saved config: region='%s' claude='%s' codex='%s' user_len=%u host='%s'",
                 in->weather_region, in->claude_domain, in->codex_domain,
                 (unsigned)strlen(in->codex_user), in->host_ip);
        notify_observers();
    } else {
        ESP_LOGW(TAG, "save config failed: %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t app_config_set_web_key(const char *key)
{
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");
    nvs_handle_t h = 0;
    ESP_RETURN_ON_ERROR(nvs_open(CFG_NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_str(h, K_WEB_KEY, key ? key : "");
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

void app_config_register_observer(void (*cb)(void))
{
    if (cb && s_observer_count < CFG_MAX_OBSERVERS) {
        s_observers[s_observer_count++] = cb;
    }
}

esp_err_t app_config_load_brightness(int *level, int *auto_brightness)
{
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");

    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(CFG_NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;  // 还没存过，保留默认
    if (err != ESP_OK) return err;

    int32_t v = 0;
    if (level && nvs_get_i32(h, K_BRIGHT, &v) == ESP_OK) {
        if (v < 5) v = 5;
        if (v > 100) v = 100;
        *level = (int)v;
    }
    if (auto_brightness && nvs_get_i32(h, K_AUTOBRIGHT, &v) == ESP_OK) {
        *auto_brightness = v ? 1 : 0;
    }
    nvs_close(h);
    return ESP_OK;
}

esp_err_t app_config_save_brightness(int level, int auto_brightness)
{
    if (level < 5) level = 5;
    if (level > 100) level = 100;
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");

    nvs_handle_t h = 0;
    ESP_RETURN_ON_ERROR(nvs_open(CFG_NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_i32(h, K_BRIGHT, level);
    if (err == ESP_OK) err = nvs_set_i32(h, K_AUTOBRIGHT, auto_brightness ? 1 : 0);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "saved brightness: level=%d auto=%d", level, auto_brightness ? 1 : 0);
    } else {
        ESP_LOGW(TAG, "save brightness failed: %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t app_config_load_volume(int *level)
{
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");

    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(CFG_NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;

    int32_t v = 0;
    if (level && nvs_get_i32(h, K_VOLUME, &v) == ESP_OK) {
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        *level = (int)v;
    }
    nvs_close(h);
    return ESP_OK;
}

esp_err_t app_config_save_volume(int level)
{
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");

    nvs_handle_t h = 0;
    ESP_RETURN_ON_ERROR(nvs_open(CFG_NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_i32(h, K_VOLUME, level);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "saved volume: level=%d", level);
    } else {
        ESP_LOGW(TAG, "save volume failed: %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t app_config_load_powersave(int *enabled, int *battery_only, int *minutes)
{
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");

    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(CFG_NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;  // 还没存过，保留默认
    if (err != ESP_OK) return err;

    int32_t v = 0;
    if (enabled && nvs_get_i32(h, K_PS_EN, &v) == ESP_OK) {
        *enabled = v ? 1 : 0;
    }
    if (battery_only && nvs_get_i32(h, K_PS_BAT, &v) == ESP_OK) {
        *battery_only = v ? 1 : 0;
    }
    if (minutes && nvs_get_i32(h, K_PS_MIN, &v) == ESP_OK) {
        if (v < 1) v = 1;        /* 下限与 save/on_ui_change 一致（原 <10 是旧钳制，会把存好的 2 分钟读成 10）*/
        if (v > 60) v = 60;
        *minutes = (int)v;
    }
    nvs_close(h);
    return ESP_OK;
}

esp_err_t app_config_save_powersave(int enabled, int battery_only, int minutes)
{
    if (minutes < 1) minutes = 1;
    if (minutes > 60) minutes = 60;
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");

    nvs_handle_t h = 0;
    ESP_RETURN_ON_ERROR(nvs_open(CFG_NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_i32(h, K_PS_EN, enabled ? 1 : 0);
    if (err == ESP_OK) err = nvs_set_i32(h, K_PS_BAT, battery_only ? 1 : 0);
    if (err == ESP_OK) err = nvs_set_i32(h, K_PS_MIN, minutes);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "saved powersave: en=%d bat=%d min=%d",
                 enabled ? 1 : 0, battery_only ? 1 : 0, minutes);
    } else {
        ESP_LOGW(TAG, "save powersave failed: %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t app_config_load_wake_enabled(int *enabled)
{
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");
    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(CFG_NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;  // 还没存过，保留默认
    if (err != ESP_OK) return err;
    int32_t v = 0;
    if (enabled && nvs_get_i32(h, K_XZ_WAKE, &v) == ESP_OK) *enabled = v ? 1 : 0;
    nvs_close(h);
    return ESP_OK;
}

esp_err_t app_config_save_wake_enabled(int enabled)
{
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");
    nvs_handle_t h = 0;
    ESP_RETURN_ON_ERROR(nvs_open(CFG_NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_i32(h, K_XZ_WAKE, enabled ? 1 : 0);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) ESP_LOGI(TAG, "saved wake word enabled=%d", enabled ? 1 : 0);
    else ESP_LOGW(TAG, "save wake enabled failed: %s", esp_err_to_name(err));
    return err;
}

esp_err_t app_config_load_sched_off(int *enabled, int *hour, int *minute)
{
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");
    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(CFG_NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;

    int32_t v = 0;
    if (enabled && nvs_get_i32(h, K_SCH_EN, &v) == ESP_OK) {
        *enabled = v ? 1 : 0;
    }
    if (nvs_get_i32(h, K_SCH_HM, &v) == ESP_OK && v >= 0 && v < 24 * 60) {
        if (hour) *hour = (int)(v / 60);
        if (minute) *minute = (int)(v % 60);
    }
    nvs_close(h);
    return ESP_OK;
}

esp_err_t app_config_save_sched_off(int enabled, int hour, int minute)
{
    if (hour < 0 || hour > 23) hour = 23;
    if (minute < 0 || minute > 59) minute = 0;
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");
    nvs_handle_t h = 0;
    ESP_RETURN_ON_ERROR(nvs_open(CFG_NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_i32(h, K_SCH_EN, enabled ? 1 : 0);
    if (err == ESP_OK) err = nvs_set_i32(h, K_SCH_HM, hour * 60 + minute);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "saved sched_off: en=%d time=%02d:%02d", enabled ? 1 : 0, hour, minute);
    } else {
        ESP_LOGW(TAG, "save sched_off failed: %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t app_config_get_client_id(char *buf, size_t len)
{
    if (!buf || len < 37) return ESP_ERR_INVALID_ARG;
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");
    nvs_handle_t h = 0;
    ESP_RETURN_ON_ERROR(nvs_open(CFG_NS, NVS_READWRITE, &h), TAG, "open");

    size_t l = len;
    esp_err_t err = nvs_get_str(h, K_CLIENTID, buf, &l);
    if (err == ESP_OK) { nvs_close(h); return ESP_OK; }

    uint8_t r[16];
    esp_fill_random(r, sizeof(r));
    r[6] = (r[6] & 0x0F) | 0x40;
    r[8] = (r[8] & 0x3F) | 0x80;
    snprintf(buf, len,
        "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        r[0],r[1],r[2],r[3],r[4],r[5],r[6],r[7],
        r[8],r[9],r[10],r[11],r[12],r[13],r[14],r[15]);
    err = nvs_set_str(h, K_CLIENTID, buf);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}
