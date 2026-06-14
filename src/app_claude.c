#include "app_claude.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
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
#include "app_time.h"
#include "app_wifi.h"
#include "ui.h"
#include "ui_data.h"

#define HTTP_BUF 4096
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

static int pct(double used, double limit)
{
    if (limit <= 0) return 0;
    int p = (int)((used / limit) * 100.0);
    if (p < 0) p = 0;
    if (p > 100) p = 100;
    return p;
}

static double jnum(const cJSON *o, const char *k)
{
    const cJSON *it = cJSON_GetObjectItem(o, k);
    return (it && cJSON_IsNumber(it)) ? it->valuedouble : 0.0;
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

    char *buf = malloc(HTTP_BUF);
    if (!buf) return;
    esp_err_t err = app_http_fetch(url, true, NULL, NULL, body, buf, HTTP_BUF, NULL);
    if (err == ESP_OK) {
        cJSON *root = cJSON_Parse(buf);
        const cJSON *data = root ? cJSON_GetObjectItem(root, "data") : NULL;
        const cJSON *limits = data ? cJSON_GetObjectItem(data, "limits") : NULL;
        if (limits) {
            double dLimit = jnum(limits, "dailyCostLimit");
            double dUsed  = jnum(limits, "currentDailyCost");
            double wLimit = jnum(limits, "weeklyOpusCostLimit");
            double wUsed  = jnum(limits, "weeklyOpusCost");
            double windowUsed = jnum(limits, "currentWindowCost");
            double rateLimit = jnum(limits, "rateLimitCost");
            snprintf(s_daily_cost, sizeof(s_daily_cost), "$%.4f /$%.2f", dUsed, dLimit);
            snprintf(s_week_cost, sizeof(s_week_cost), "$%.4f / $%.2f", wUsed, wLimit);
            s_daily_pct = pct(dUsed, dLimit);
            s_week_pct  = pct(wUsed, wLimit);
            s_window_pct = pct(windowUsed, rateLimit);
            format_today(s_week_date, sizeof(s_week_date));
            lvgl_port_lock(); lv_async_call(usage_async_cb, NULL); lvgl_port_unlock();
            ESP_LOGI(TAG, "claude updated: daily %.4f/%.2f weekly %.4f/%.2f window %.4f/%.2f",
                     dUsed, dLimit, wUsed, wLimit, windowUsed, rateLimit);
        } else {
            ESP_LOGW(TAG, "claude response parse failed");
        }
        cJSON_Delete(root);
    } else {
        ESP_LOGW(TAG, "claude fetch failed: %s", esp_err_to_name(err));
    }
    free(buf);
}

static void claude_task(void *arg)
{
    (void)arg;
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
    return ESP_OK;
}
