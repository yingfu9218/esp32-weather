#include "app_claude.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "app_config.h"
#include "app_http.h"
#include "app_wifi.h"
#include "ui.h"
#include "ui_data.h"

#define HTTP_BUF 4096
#define POLL_MS 30000

static const char *TAG = "app_claude";
static TaskHandle_t s_task;
static volatile bool s_active;

// ---- 落 UI ----
static char s_daily_cost[40], s_week_cost[40], s_upd[24];
static int s_daily_pct, s_week_pct;

static void usage_async_cb(void *a)
{
    (void)a;
    ui_claude_usage_update(s_daily_cost, s_daily_pct, s_week_cost, s_week_pct, s_upd);
}

static int pct(double used, double limit)
{
    if (limit <= 0) return 0;
    int p = (int)((used / limit) * 100.0 + 0.5);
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

static void do_refresh(void)
{
    if (!app_wifi_is_connected()) return;
    app_config_t cfg;
    if (app_config_load(&cfg) != ESP_OK) return;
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
            snprintf(s_daily_cost, sizeof(s_daily_cost), "$%.4f /$%.2f", dUsed, dLimit);
            snprintf(s_week_cost, sizeof(s_week_cost), "$%.4f / $%.2f", wUsed, wLimit);
            s_daily_pct = pct(dUsed, dLimit);
            s_week_pct  = pct(wUsed, wLimit);
            strncpy(s_upd, "刚刚更新", sizeof(s_upd) - 1);
            lvgl_port_lock(); lv_async_call(usage_async_cb, NULL); lvgl_port_unlock();
        }
        cJSON_Delete(root);
    }
    free(buf);
}

static void claude_task(void *arg)
{
    (void)arg;
    while (1) {
        if (!s_active) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  // 页面没开 → 挂起
            continue;
        }
        do_refresh();
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(POLL_MS));  // 30s 或被唤醒
    }
}

// page4 LOADED/UNLOADED + 刷新热区 都走这里（在 LVGL 上下文调用）
static void on_active(bool active)
{
    s_active = active;
    if (s_task) xTaskNotifyGive(s_task);
}

static void on_config_changed(void)
{
    if (s_task) xTaskNotifyGive(s_task);  // 页面开着才会真抓
}

esp_err_t app_claude_init(void)
{
    ui_register_claude_active_cb(on_active);
    app_config_register_observer(on_config_changed);
    BaseType_t ret = xTaskCreate(claude_task, "app_claude", 8192, NULL, 3, &s_task);
    return ret == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
