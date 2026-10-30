#include "app_claude.h"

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
#include "app_claude_stats.h"
#include "app_config.h"
#include "app_http.h"
#include "app_time.h"
#include "app_wifi.h"
#include "ui.h"
#include "ui_data.h"

#define HTTP_BUF 4096     // /api/usage 响应约 500B，留余量
#define POLL_MS 60000
#define DEFAULT_PATH "/api/usage"

/*
 * 数据源：局域网内运行的 claudeapi/claudeapi.py（无鉴权，明文 HTTP）。
 * 配置里的地址可写 host:port、http://host:port 或完整 URL；没写路径时补 /api/usage。
 */
static const char *TAG = "app_claude";
static TaskHandle_t s_task;
static volatile bool s_active;
static volatile bool s_refresh_once;
static SemaphoreHandle_t s_cfg_lock;
static app_config_t s_cfg_tmp;   // 仅 config_snapshot_refresh 使用（持 s_cfg_lock）
static char s_url[128];          // s_cfg_lock

static claude_usage_t s_usage;

static void usage_async_cb(void *a)
{
    (void)a;
    ui_claude_update(&s_usage);
}

// 补协议（默认 http://）与路径（默认 /api/usage）。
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
    // 读 NVS 进静态临时区，避免占用调用者（可能是 httpd）的栈
    if (s_cfg_lock) xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    if (app_config_load(&s_cfg_tmp) != ESP_OK) {
        ESP_LOGW(TAG, "load claude config failed");
        memset(&s_cfg_tmp, 0, sizeof(s_cfg_tmp));
    }
    if (s_cfg_tmp.claude_domain[0]) normalize_url(s_cfg_tmp.claude_domain, s_url, sizeof(s_url));
    else s_url[0] = '\0';
    if (s_cfg_lock) xSemaphoreGive(s_cfg_lock);
}

static int pct_round(double v)
{
    int p = (int)floor(v + 0.5);
    return p < 0 ? 0 : (p > 100 ? 100 : p);
}

static void do_refresh(void)
{
    if (!app_wifi_is_connected()) {
        ESP_LOGW(TAG, "wifi not connected, skip claude refresh");
        return;
    }

    char url[sizeof(s_url)];
    xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    snprintf(url, sizeof(url), "%s", s_url);
    xSemaphoreGive(s_cfg_lock);
    if (url[0] == '\0') {
        ESP_LOGW(TAG, "claude api url empty, skip");
        return;
    }

    char *buf = heap_caps_malloc(HTTP_BUF, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        ESP_LOGW(TAG, "claude buffer alloc failed: largest_spiram=%u",
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
        return;
    }

    ESP_LOGI(TAG, "refresh claude %s", url);
    size_t out_len = 0;
    int status = 0;
    esp_err_t err = app_http_fetch_ex(url, false, NULL, NULL, NULL, buf, HTTP_BUF, &out_len, &status);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "claude fetch failed: %s (status %d)", esp_err_to_name(err), status);
        goto out;
    }

    app_claude_stats_t st;
    if (!app_claude_parse_usage_json(buf, &st)) {
        ESP_LOGW(TAG, "claude response parse failed: len=%u preview='%.*s'",
                 (unsigned)out_len, out_len > 160 ? 160 : (int)out_len, buf);
        goto out;
    }
    // 缺失的窗口按"未用"处理；窗口已过期说明额度已重置，服务端缓存可能还没刷新
    time_t now = time(NULL);
    int r5 = st.have_5h ? pct_round(st.remain_5h_pct) : 100;
    int r7 = st.have_7d ? pct_round(st.remain_7d_pct) : 100;
    bool synced = app_time_is_synced();
    if (synced && st.reset_5h_at > 0 && st.reset_5h_at <= (long long)now) r5 = 100;
    if (synced && st.reset_7d_at > 0 && st.reset_7d_at <= (long long)now) r7 = 100;
    s_usage = (claude_usage_t){
        .valid = 1,
        .remain_5h_pct = r5, .remain_7d_pct = r7,
        .reset_5h_at = st.reset_5h_at, .reset_7d_at = st.reset_7d_at,
    };
    lvgl_port_lock(); lv_async_call(usage_async_cb, NULL); lvgl_port_unlock();
    ESP_LOGI(TAG, "claude updated: 5h remain=%d%% 7d remain=%d%%", r5, r7);
out:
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
    // 只在页面打开时才需要立即重抓；平时不抓
    if (s_active) {
        s_refresh_once = true;
        if (s_task) xTaskNotifyGive(s_task);
    }
}

esp_err_t app_claude_init(void)
{
    s_cfg_lock = xSemaphoreCreateMutex();
    if (!s_cfg_lock) return ESP_ERR_NO_MEM;
    config_snapshot_refresh();

    ui_register_claude_active_cb(on_active);
    // 8KB 工作栈放 PSRAM；不在该任务里碰 NVS（用上面的内存快照）
    BaseType_t ret = xTaskCreatePinnedToCoreWithCaps(claude_task, "app_claude", 8192, NULL, 3,
                                                     &s_task, tskNO_AFFINITY, MALLOC_CAP_SPIRAM);
    if (ret != pdPASS) return ESP_ERR_NO_MEM;
    app_config_register_observer(on_config_changed);
    ESP_LOGI(TAG, "claude init");
    return ESP_OK;
}
