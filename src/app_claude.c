#include "app_claude.h"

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
#include "app_config.h"
#include "app_http.h"
#include "app_claude_stats.h"
#include "app_time.h"
#include "app_wifi.h"
#include "ui.h"
#include "ui_data.h"

#define HTTP_BUF 8192
#define POLL_MS 30000

static const char *TAG = "app_claude";
static TaskHandle_t s_task;
static volatile bool s_active;
static volatile bool s_refresh_once;
static SemaphoreHandle_t s_cfg_lock;
static app_config_t s_cfg;

// ---- 落 UI ----
static char s_daily_cost[40], s_week_cost[40], s_week_date[24];
static int s_daily_pct, s_week_pct, s_window_pct;

static void usage_async_cb(void *a)
{
    (void)a;
    ui_claude_usage_update(s_daily_cost, s_daily_pct, s_week_cost, s_week_pct,
                           s_window_pct, s_week_date);
}

static void normalize_domain(const char *in, char *out, size_t cap)
{
    // 去掉协议前缀，统一拼 https://
    const char *p = in;
    if (strncmp(p, "https://", 8) == 0) p += 8;
    else if (strncmp(p, "http://", 7) == 0) p += 7;
    snprintf(out, cap, "https://%s", p);
    size_t n = strlen(out);  // 去掉结尾斜杠
    if (n > 0 && out[n - 1] == '/') out[n - 1] = '\0';
}

static void format_today(char *out, size_t cap)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_year + 1900 < 2024) {
        snprintf(out, cap, "--");
        return;
    }
    snprintf(out, cap, "%d月%d日", tm.tm_mon + 1, tm.tm_mday);
}

static void config_snapshot_refresh(void)
{
    app_config_t cfg;
    if (app_config_load(&cfg) != ESP_OK) {
        ESP_LOGW(TAG, "load claude config failed");
        memset(&cfg, 0, sizeof(cfg));
    }

    if (s_cfg_lock) xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    s_cfg = cfg;
    if (s_cfg_lock) xSemaphoreGive(s_cfg_lock);
}

static void config_snapshot_copy(app_config_t *out)
{
    if (!out) return;
    if (s_cfg_lock) xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    *out = s_cfg;
    if (s_cfg_lock) xSemaphoreGive(s_cfg_lock);
}

static void do_refresh(void)
{
    if (!app_wifi_is_connected()) {
        ESP_LOGW(TAG, "wifi not connected, skip claude refresh");
        return;
    }
    if (!app_time_is_synced()) {
        ESP_LOGW(TAG, "time not synced, skip claude refresh");
        return;
    }
    app_config_t cfg;
    config_snapshot_copy(&cfg);
    if (cfg.claude_domain[0] == '\0' || cfg.claude_appid[0] == '\0') {
        ESP_LOGW(TAG, "claude domain/appid empty, skip");
        return;
    }

    char base[128];
    normalize_domain(cfg.claude_domain, base, sizeof(base));
    char url[160];
    snprintf(url, sizeof(url), "%s/apiStats/api/user-stats", base);
    char body[96];
    snprintf(body, sizeof(body), "{\"apiId\":\"%s\"}", cfg.claude_appid);
    ESP_LOGI(TAG, "refresh claude domain=%s appid_len=%u", base, (unsigned)strlen(cfg.claude_appid));

    char *buf = heap_caps_malloc(HTTP_BUF, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) buf = heap_caps_malloc(HTTP_BUF, MALLOC_CAP_8BIT);
    if (!buf) {
        ESP_LOGW(TAG, "claude response buffer alloc failed: cap=%u free_8bit=%u largest_8bit=%u largest_spiram=%u",
                 (unsigned)HTTP_BUF,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
        return;
    }
    size_t out_len = 0;
    esp_err_t err = app_http_fetch(url, true, NULL, NULL, body, buf, HTTP_BUF, &out_len);
    if (err == ESP_OK) {
        app_claude_stats_t stats;
        if (app_claude_parse_usage_json(buf, &stats)) {
            snprintf(s_daily_cost, sizeof(s_daily_cost), "%s", stats.daily_cost);
            snprintf(s_week_cost, sizeof(s_week_cost), "%s", stats.week_cost);
            s_daily_pct = stats.daily_pct;
            s_week_pct  = stats.week_pct;
            s_window_pct = stats.window_pct;
            format_today(s_week_date, sizeof(s_week_date));
            lvgl_port_lock(); lv_async_call(usage_async_cb, NULL); lvgl_port_unlock();
            ESP_LOGI(TAG, "claude updated: daily=%s %d%% weekly=%s %d%% window=%d%%",
                     s_daily_cost, s_daily_pct, s_week_cost, s_week_pct, s_window_pct);
        } else {
            ESP_LOGW(TAG, "claude response parse failed: len=%u preview='%.*s'",
                     (unsigned)out_len, out_len > 160 ? 160 : (int)out_len, buf);
        }
    } else {
        ESP_LOGW(TAG, "claude fetch failed: %s", esp_err_to_name(err));
    }
    heap_caps_free(buf);
}

static void claude_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "claude task started");
    while (1) {
        if (!s_active && !s_refresh_once) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  // 页面没开 → 挂起
            continue;
        }
        s_refresh_once = false;
        do_refresh();
        TickType_t wait = s_active ? pdMS_TO_TICKS(POLL_MS) : portMAX_DELAY;
        ulTaskNotifyTake(pdTRUE, wait);  // 页面打开时轮询，否则只等下一次显式唤醒
    }
}

// page4 LOADED/UNLOADED + 刷新热区 都走这里（在 LVGL 上下文调用）
static void on_active(bool active)
{
    s_active = active;
    if (active) s_refresh_once = true;
    ESP_LOGI(TAG, "claude page active=%d", active ? 1 : 0);
    if (s_task) xTaskNotifyGive(s_task);
}

static void on_config_changed(void)
{
    config_snapshot_refresh();
    s_refresh_once = true;
    if (s_task) xTaskNotifyGive(s_task);
}

static void on_net(bool connected)
{
    if (connected) {
        s_refresh_once = true;
        if (s_task) xTaskNotifyGive(s_task);
    }
}

static void on_time_synced(void)
{
    s_refresh_once = true;
    if (s_task) xTaskNotifyGive(s_task);
}

esp_err_t app_claude_init(void)
{
    s_cfg_lock = xSemaphoreCreateMutex();
    if (!s_cfg_lock) return ESP_ERR_NO_MEM;
    config_snapshot_refresh();

    ui_register_claude_active_cb(on_active);
    /*
     * Keep the large HTTPS worker stack in PSRAM, but never call NVS from it.
     * NVS flash access disables cache, so do_refresh() uses the RAM snapshot above.
     */
    BaseType_t ret = xTaskCreatePinnedToCoreWithCaps(claude_task, "app_claude", 8192, NULL, 3,
                                                     &s_task, tskNO_AFFINITY, MALLOC_CAP_SPIRAM);
    if (ret != pdPASS) return ESP_ERR_NO_MEM;

    app_wifi_register_observer(on_net);
    app_time_register_sync_observer(on_time_synced);
    app_config_register_observer(on_config_changed);
    s_refresh_once = true;
    xTaskNotifyGive(s_task);
    ESP_LOGI(TAG, "claude init scheduled refresh");
    return ESP_OK;
}
