#include "app_claude.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "cJSON.h"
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

#define HTTP_BUF 16384  // /api/v1/keys 每个 key 约 2~3KB（含 group 对象）
#define POLL_MS 30000

static const char *TAG = "app_claude";
static TaskHandle_t s_task;
static volatile bool s_active;
static volatile bool s_refresh_once;
static SemaphoreHandle_t s_cfg_lock;

/*
 * 认证：配置里存的是 sub2api 的 refresh_token（rt_ 开头）。它是一次性的——
 * POST /api/v1/auth/refresh 用掉后立即作废并返回新的 access_token + refresh_token，
 * 所以每次轮换后必须把新 refresh_token 回写 NVS，否则重启后就失效。
 * access_token 只放内存（24h 有效），到期前或收到 401 时用 refresh_token 重新换取。
 */
static app_config_t s_cfg_tmp;          // 仅 config_snapshot_refresh 使用（持 s_cfg_lock）
static char s_domain[96];               // s_cfg_lock
static char s_rt[128];                  // 当前有效 refresh_token，s_cfg_lock
static bool s_rt_pending;               // s_rt 尚未写回 NVS，s_cfg_lock
static volatile bool s_persist_running;
static volatile bool s_auth_dead;       // refresh_token 被服务器拒绝，等用户重新配置
static volatile bool s_access_invalid;  // 配置变更 → 丢弃缓存的 access_token
static char *s_access;                  // PSRAM，仅 claude 任务使用
static int64_t s_access_until_us;       // 同上，esp_timer 时间轴

#define ACCESS_CAP 512
#define RT_PREFIX "rt_"

// ---- 落 UI ----
static claude_usage_t s_usage;

static void usage_async_cb(void *a)
{
    (void)a;
    ui_claude_update(&s_usage);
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

static void config_snapshot_refresh(void)
{
    // 读 NVS 进静态临时区，避免占用调用者（可能是 httpd）的栈
    if (s_cfg_lock) xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    if (app_config_load(&s_cfg_tmp) != ESP_OK) {
        ESP_LOGW(TAG, "load claude config failed");
        memset(&s_cfg_tmp, 0, sizeof(s_cfg_tmp));
    }
    snprintf(s_domain, sizeof(s_domain), "%s", s_cfg_tmp.claude_domain);
    // 轮换后的新 token 还没落盘时，NVS 里是已作废的旧值，不能覆盖内存里的新值
    if (!s_rt_pending && strcmp(s_cfg_tmp.claude_appid, s_rt) != 0) {
        snprintf(s_rt, sizeof(s_rt), "%s", s_cfg_tmp.claude_appid);
        s_access_invalid = true;   // 用户换了 refresh_token → 重新换 access_token
    }
    s_auth_dead = false;           // 配置被保存过，允许重试一次
    if (s_cfg_lock) xSemaphoreGive(s_cfg_lock);
}

// 写 flash 必须在内部 RAM 栈上（claude 任务栈在 PSRAM），故起一个短命内部栈任务落盘。
static void persist_task(void *arg)
{
    (void)arg;
    char t[sizeof(s_rt)];
    xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    snprintf(t, sizeof(t), "%s", s_rt);
    xSemaphoreGive(s_cfg_lock);

    esp_err_t err = app_config_save_claude_token(t);
    if (err == ESP_OK) {
        xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
        if (strcmp(s_rt, t) == 0) s_rt_pending = false;
        xSemaphoreGive(s_cfg_lock);
        ESP_LOGI(TAG, "refresh_token persisted");
    } else {
        ESP_LOGE(TAG, "persist refresh_token failed: %s (will retry)", esp_err_to_name(err));
    }
    s_persist_running = false;
    vTaskDelete(NULL);
}

static void persist_rt_async(void)
{
    if (s_persist_running) return;
    s_persist_running = true;
    if (xTaskCreate(persist_task, "claude_persist", 3072, NULL, 3, NULL) != pdPASS) {
        s_persist_running = false;
        ESP_LOGE(TAG, "persist task create failed");
    }
}

// 用 refresh_token 换新的 access_token，并轮换保存新的 refresh_token。
// 返回 true 表示 s_access 可用。
static bool auth_refresh(const char *base, char *buf, size_t cap)
{
    char rt[sizeof(s_rt)];
    xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    snprintf(rt, sizeof(rt), "%s", s_rt);
    xSemaphoreGive(s_cfg_lock);

    char url[192], body[sizeof(rt) + 24];
    snprintf(url, sizeof(url), "%s/api/v1/auth/refresh", base);
    snprintf(body, sizeof(body), "{\"refresh_token\":\"%s\"}", rt);

    size_t len = 0;
    int status = 0;
    ESP_LOGI(TAG, "refreshing access token");
    esp_err_t err = app_http_fetch_ex(url, true, NULL, NULL, body, buf, cap, &len, &status);
    if (err != ESP_OK) {
        if (status == 400 || status == 401) {
            s_auth_dead = true;
            ESP_LOGE(TAG, "refresh_token rejected (HTTP %d): re-login and paste a new refresh_token in web admin", status);
        } else {
            ESP_LOGW(TAG, "token refresh failed: %s (status %d)", esp_err_to_name(err), status);
        }
        return false;
    }

    bool ok = false;
    cJSON *root = cJSON_Parse(buf);
    const cJSON *data = root ? cJSON_GetObjectItem(root, "data") : NULL;
    const cJSON *at = cJSON_IsObject(data) ? cJSON_GetObjectItem(data, "access_token") : NULL;
    const cJSON *nrt = cJSON_IsObject(data) ? cJSON_GetObjectItem(data, "refresh_token") : NULL;
    const cJSON *exp = cJSON_IsObject(data) ? cJSON_GetObjectItem(data, "expires_in") : NULL;
    if (cJSON_IsString(at) && at->valuestring && strlen(at->valuestring) < ACCESS_CAP) {
        snprintf(s_access, ACCESS_CAP, "%s", at->valuestring);
        // 提前 10 分钟续期；expires_in 缺失按 1 小时保守处理
        int64_t life = cJSON_IsNumber(exp) ? (int64_t)exp->valuedouble : 3600;
        life = life > 1200 ? life - 600 : life / 2;
        s_access_until_us = esp_timer_get_time() + life * 1000000LL;
        s_access_invalid = false;
        ok = true;
        // 旧 refresh_token 已作废：先更新内存再异步落盘
        if (cJSON_IsString(nrt) && nrt->valuestring && nrt->valuestring[0] &&
            strlen(nrt->valuestring) < sizeof(s_rt)) {
            xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
            snprintf(s_rt, sizeof(s_rt), "%s", nrt->valuestring);
            s_rt_pending = true;
            xSemaphoreGive(s_cfg_lock);
            persist_rt_async();
        }
    } else {
        ESP_LOGW(TAG, "token refresh response unexpected: len=%u", (unsigned)len);
    }
    cJSON_Delete(root);
    return ok;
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
    if (s_auth_dead) {
        ESP_LOGW(TAG, "refresh_token invalid, waiting for new config");
        return;
    }

    char base[128], rt0[8] = {0};
    bool pending;
    xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    if (s_domain[0]) normalize_domain(s_domain, base, sizeof(base)); else base[0] = '\0';
    snprintf(rt0, sizeof(rt0), "%.3s", s_rt);
    pending = s_rt_pending;
    xSemaphoreGive(s_cfg_lock);
    if (base[0] == '\0' || rt0[0] == '\0') {
        ESP_LOGW(TAG, "claude domain/refresh_token empty, skip");
        return;
    }
    if (strcmp(rt0, RT_PREFIX) != 0) {
        ESP_LOGW(TAG, "claude token is not a refresh_token (expect rt_ prefix): use the refresh_token from login");
        return;
    }
    if (pending) persist_rt_async();   // 上次落盘失败则重试

    if (!s_access) s_access = heap_caps_malloc(ACCESS_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char *buf = heap_caps_malloc(HTTP_BUF, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char *auth = heap_caps_malloc(ACCESS_CAP + 8, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_access || !buf || !auth) {
        ESP_LOGW(TAG, "claude buffer alloc failed: largest_spiram=%u",
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
        goto out;
    }

    if (s_access_invalid || s_access[0] == '\0' || esp_timer_get_time() >= s_access_until_us) {
        if (!auth_refresh(base, buf, HTTP_BUF)) goto out;
    }

    char url[192];
    snprintf(url, sizeof(url), "%s/api/v1/keys?page=1&page_size=5&status=active", base);
    ESP_LOGI(TAG, "refresh claude %s", base);
    size_t out_len = 0;
    int status = 0;
    esp_err_t err = ESP_FAIL;
    for (int attempt = 0; attempt < 2; attempt++) {
        snprintf(auth, ACCESS_CAP + 8, "Bearer %s", s_access);
        err = app_http_fetch_ex(url, false, "Authorization", auth, NULL, buf, HTTP_BUF, &out_len, &status);
        if (err == ESP_OK || status != 401 || attempt == 1) break;
        ESP_LOGW(TAG, "access token rejected (401), refreshing");
        if (!auth_refresh(base, buf, HTTP_BUF)) goto out;
    }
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
    s_usage = (claude_usage_t){
        .valid = 1,
        .usage_5h = st.usage_5h, .limit_5h = st.limit_5h,
        .usage_1d = st.usage_1d, .limit_1d = st.limit_1d,
        .usage_7d = st.usage_7d, .limit_7d = st.limit_7d,
        .reset_5h_at = st.reset_5h_at, .reset_7d_at = st.reset_7d_at,
    };
    lvgl_port_lock(); lv_async_call(usage_async_cb, NULL); lvgl_port_unlock();
    ESP_LOGI(TAG, "claude updated: 1d=%.2f/%.0f 5h=%.2f/%.0f 7d=%.2f/%.0f",
             st.usage_1d, st.limit_1d, st.usage_5h, st.limit_5h, st.usage_7d, st.limit_7d);
out:
    heap_caps_free(auth);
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
