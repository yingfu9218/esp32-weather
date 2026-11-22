#include "app_antigravity.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "app_antigravity_stats.h"
#include "app_config.h"
#include "app_http.h"
#include "app_time.h"
#include "app_wifi.h"
#include "ui.h"
#include "ui_data.h"

#define HTTP_BUF 4096
#define POLL_MS 60000
#define DEFAULT_PATH "/api/usage"

/*
 * 数据源：局域网内运行的 claudeapi/antigravityapi.py（无鉴权，明文 HTTP）。
 * 配置里的地址可写 host:port、http://host:port 或完整 URL；没写路径时补 /api/usage。
 */
static const char *TAG = "app_agy";
static TaskHandle_t s_task;
static volatile bool s_active;
static volatile bool s_refresh_once;
static SemaphoreHandle_t s_cfg_lock;
static app_config_t s_cfg_tmp;
static char s_url[128];

static antigravity_usage_t s_usage;

static void usage_async_cb(void *a)
{
    (void)a;
    ui_antigravity_update(&s_usage);
}

static void normalize_url(const char *in, char *out, size_t cap)
{
    const char *p = in;
    bool has_scheme = strncmp(p, "http://", 7) == 0 || strncmp(p, "https://", 8) == 0;
    const char *host = has_scheme ? strstr(p, "://") + 3 : p;
    bool has_path = strchr(host, '/') != NULL;
    snprintf(out, cap, "%s%s%s", has_scheme ? "" : "http://", p, has_path ? "" : DEFAULT_PATH);
}

static void config_snapshot_refresh(void)
{
    if (s_cfg_lock) xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    if (app_config_load(&s_cfg_tmp) != ESP_OK) {
        ESP_LOGW(TAG, "load antigravity config failed");
        memset(&s_cfg_tmp, 0, sizeof(s_cfg_tmp));
    }
    if (s_cfg_tmp.antigravity_domain[0]) {
        normalize_url(s_cfg_tmp.antigravity_domain, s_url, sizeof(s_url));
    } else {
        s_url[0] = '\0';
    }
    if (s_cfg_lock) xSemaphoreGive(s_cfg_lock);
}

static int pct_round(double v)
{
    int p = (int)floor(v + 0.5);
    return p < 0 ? 0 : (p > 100 ? 100 : p);
}

static agy_bucket_t to_ui_bucket(const app_agy_bucket_stats_t *src, bool synced, time_t now)
{
    agy_bucket_t out = {0};
    if (!src->have) return out;
    int r = pct_round(src->remain_pct);
    if (synced && src->reset_at > 0 && src->reset_at <= (long long)now) r = 100;
    out.valid = 1;
    out.remain_pct = r;
    out.reset_at = src->reset_at;
    return out;
}

static void do_refresh(void)
{
    if (!app_wifi_is_connected()) {
        ESP_LOGW(TAG, "wifi not connected, skip antigravity refresh");
        return;
    }

    char url[sizeof(s_url)];
    xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    snprintf(url, sizeof(url), "%s", s_url);
    xSemaphoreGive(s_cfg_lock);
    if (url[0] == '\0') {
        ESP_LOGW(TAG, "antigravity api url empty, skip");
        return;
    }

    char *buf = heap_caps_malloc(HTTP_BUF, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        ESP_LOGW(TAG, "antigravity buffer alloc failed: largest_spiram=%u",
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
        return;
    }

    ESP_LOGI(TAG, "refresh antigravity %s", url);
    size_t out_len = 0;
    int status = 0;
    esp_err_t err = app_http_fetch_ex(url, false, NULL, NULL, NULL, buf, HTTP_BUF, &out_len, &status);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "antigravity fetch failed: %s (status %d)", esp_err_to_name(err), status);
        goto out;
    }

    app_antigravity_stats_t st;
    if (!app_antigravity_parse_usage_json(buf, &st)) {
        ESP_LOGW(TAG, "antigravity response parse failed: len=%u preview='%.*s'",
                 (unsigned)out_len, out_len > 160 ? 160 : (int)out_len, buf);
        goto out;
    }

    time_t now = time(NULL);
    bool synced = app_time_is_synced();
    s_usage = (antigravity_usage_t){
        .valid = 1,
        .gemini_5h = to_ui_bucket(&st.gemini_5h, synced, now),
        .gemini_7d = to_ui_bucket(&st.gemini_7d, synced, now),
        .claude_5h = to_ui_bucket(&st.claude_5h, synced, now),
        .claude_7d = to_ui_bucket(&st.claude_7d, synced, now),
        .argon_7d  = to_ui_bucket(&st.argon_7d, synced, now),
    };
    lvgl_port_lock();
    lv_async_call(usage_async_cb, NULL);
    lvgl_port_unlock();
    ESP_LOGI(TAG, "antigravity updated: gemini=%d%%/%d%% claude=%d%%/%d%% argon=%d%%",
             s_usage.gemini_5h.remain_pct, s_usage.gemini_7d.remain_pct,
             s_usage.claude_5h.remain_pct, s_usage.claude_7d.remain_pct,
             s_usage.argon_7d.remain_pct);
out:
    heap_caps_free(buf);
}

static void antigravity_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "antigravity task started");
    while (1) {
        if (!s_active && !s_refresh_once) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        s_refresh_once = false;
        do_refresh();
        TickType_t wait = s_active ? pdMS_TO_TICKS(POLL_MS) : portMAX_DELAY;
        ulTaskNotifyTake(pdTRUE, wait);
    }
}

static void on_active(bool active)
{
    s_active = active;
    if (active) s_refresh_once = true;
    ESP_LOGI(TAG, "antigravity page active=%d", active ? 1 : 0);
    if (s_task) xTaskNotifyGive(s_task);
}

static void on_config_changed(void)
{
    config_snapshot_refresh();
    if (s_active) {
        s_refresh_once = true;
        if (s_task) xTaskNotifyGive(s_task);
    }
}

esp_err_t app_antigravity_init(void)
{
    s_cfg_lock = xSemaphoreCreateMutex();
    if (!s_cfg_lock) return ESP_ERR_NO_MEM;
    config_snapshot_refresh();

    ui_register_antigravity_active_cb(on_active);
    BaseType_t ret = xTaskCreatePinnedToCoreWithCaps(antigravity_task, "app_agy", 8192, NULL, 3,
                                                     &s_task, tskNO_AFFINITY, MALLOC_CAP_SPIRAM);
    if (ret != pdPASS) return ESP_ERR_NO_MEM;
    app_config_register_observer(on_config_changed);
    ESP_LOGI(TAG, "antigravity init");
    return ESP_OK;
}
