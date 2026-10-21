#include "app_codex.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "app_codex_stats.h"
#include "app_config.h"
#include "app_http.h"
#include "app_time.h"
#include "app_wifi.h"
#include "ui.h"
#include "ui_data.h"

#define HTTP_BUF 16384            // /admin/openai-accounts 每个账号约 2KB，多账号留余量
#define POLL_MS 60000
#define CODEX_ACCOUNT "codex_c"   // 固定只取这个账号的额度

/*
 * 数据源：claude-relay-service 管理接口 GET /admin/openai-accounts（Bearer 管理员 token）。
 * 管理员 token 是会过期的登录会话，所以配置账号密码时设备自己 POST /web/auth/login
 * 取 token，到期前或遇到 401 时重新登录；只填了手动 token 则用它直到 401。
 * token 只放内存，不写 NVS（任务栈在 PSRAM，不能碰 flash）。
 */
static const char *TAG = "app_codex";
static TaskHandle_t s_task;
static volatile bool s_active;
static volatile bool s_refresh_once;
static SemaphoreHandle_t s_cfg_lock;
static app_config_t s_cfg;               // s_cfg_lock 保护（含 codex_* 字段）
static volatile bool s_reset_auth;       // 配置变更 → 丢弃内存 token、允许重试
static volatile bool s_auth_dead;        // 401 且无法重新登录，等用户改配置
static char s_token[96];                 // 仅 codex 任务使用
static int64_t s_token_until_us;         // 0=到期时间未知（手动 token）

static codex_usage_t s_usage;

static void usage_async_cb(void *a)
{
    (void)a;
    ui_codex_update(&s_usage);
}

static void normalize_domain(const char *in, char *out, size_t cap)
{
    const char *p = in;
    if (strncmp(p, "https://", 8) == 0) p += 8;
    else if (strncmp(p, "http://", 7) == 0) p += 7;
    snprintf(out, cap, "https://%s", p);
    size_t n = strlen(out);
    if (n > 0 && out[n - 1] == '/') out[n - 1] = '\0';
}

static void config_snapshot_refresh(void)
{
    if (s_cfg_lock) xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    if (app_config_load(&s_cfg) != ESP_OK) {
        ESP_LOGW(TAG, "load codex config failed");
        memset(&s_cfg, 0, sizeof(s_cfg));
    }
    s_reset_auth = true;
    s_auth_dead = false;
    if (s_cfg_lock) xSemaphoreGive(s_cfg_lock);
}

static int pct_round(double v)
{
    int p = (int)floor(v + 0.5);
    return p < 0 ? 0 : (p > 100 ? 100 : p);
}

// 登录取管理员 token；失败返回 false（401/400 视为账号密码错误）。
static bool crs_login(const char *base, const char *user, const char *pass, char *buf, size_t cap)
{
    cJSON *b = cJSON_CreateObject();
    cJSON_AddStringToObject(b, "username", user);
    cJSON_AddStringToObject(b, "password", pass);
    char *body = cJSON_PrintUnformatted(b);
    cJSON_Delete(b);
    if (!body) return false;

    char url[192];
    snprintf(url, sizeof(url), "%s/web/auth/login", base);
    size_t len = 0;
    int status = 0;
    ESP_LOGI(TAG, "codex login");
    esp_err_t err = app_http_fetch_ex(url, true, NULL, NULL, body, buf, cap, &len, &status);
    cJSON_free(body);
    if (err != ESP_OK) {
        if (status == 400 || status == 401) {
            s_auth_dead = true;
            ESP_LOGE(TAG, "codex login rejected (HTTP %d): check username/password in web admin", status);
        } else {
            ESP_LOGW(TAG, "codex login failed: %s (status %d)", esp_err_to_name(err), status);
        }
        return false;
    }
    long long exp_s = 0;
    if (!app_codex_parse_login_json(buf, s_token, sizeof(s_token), &exp_s)) {
        ESP_LOGW(TAG, "codex login response unexpected: len=%u", (unsigned)len);
        return false;
    }
    // 提前 10 分钟续期；服务器没给有效期按 1 小时保守处理
    long long life = exp_s > 1200 ? exp_s - 600 : (exp_s > 0 ? exp_s / 2 : 3600);
    s_token_until_us = esp_timer_get_time() + life * 1000000LL;
    return true;
}

static void do_refresh(void)
{
    if (!app_wifi_is_connected()) {
        ESP_LOGW(TAG, "wifi not connected, skip codex refresh");
        return;
    }
    if (!app_time_is_synced()) {
        ESP_LOGW(TAG, "time not synced, skip codex refresh");
        return;
    }
    if (s_auth_dead) {
        ESP_LOGW(TAG, "codex auth invalid, waiting for new config");
        return;
    }

    char base[128], user[sizeof(s_cfg.codex_user)], pass[sizeof(s_cfg.codex_pass)];
    char manual[sizeof(s_cfg.codex_token)];
    xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    if (s_cfg.codex_domain[0]) normalize_domain(s_cfg.codex_domain, base, sizeof(base)); else base[0] = '\0';
    snprintf(user, sizeof(user), "%s", s_cfg.codex_user);
    snprintf(pass, sizeof(pass), "%s", s_cfg.codex_pass);
    snprintf(manual, sizeof(manual), "%s", s_cfg.codex_token);
    if (s_reset_auth) {
        s_token[0] = '\0';
        s_token_until_us = 0;
        s_reset_auth = false;
    }
    xSemaphoreGive(s_cfg_lock);

    bool can_login = user[0] && pass[0];
    if (base[0] == '\0' || (!can_login && manual[0] == '\0')) {
        ESP_LOGW(TAG, "codex domain/credentials empty, skip");
        return;
    }

    char *buf = heap_caps_malloc(HTTP_BUF, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char *auth = heap_caps_malloc(sizeof(s_token) + 8, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf || !auth) {
        ESP_LOGW(TAG, "codex buffer alloc failed: largest_spiram=%u",
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
        goto out;
    }

    if (s_token[0] == '\0' && !can_login) snprintf(s_token, sizeof(s_token), "%s", manual);
    if (can_login && (s_token[0] == '\0' ||
                      (s_token_until_us && esp_timer_get_time() >= s_token_until_us))) {
        if (!crs_login(base, user, pass, buf, HTTP_BUF)) goto out;
    }

    char url[192];
    snprintf(url, sizeof(url), "%s/admin/openai-accounts", base);
    ESP_LOGI(TAG, "refresh codex %s", base);
    size_t out_len = 0;
    int status = 0;
    esp_err_t err = ESP_FAIL;
    for (int attempt = 0; attempt < 2; attempt++) {
        snprintf(auth, sizeof(s_token) + 8, "Bearer %s", s_token);
        err = app_http_fetch_ex(url, false, "Authorization", auth, NULL, buf, HTTP_BUF, &out_len, &status);
        if (err == ESP_OK || status != 401 || attempt == 1) break;
        if (!can_login) {
            s_auth_dead = true;
            ESP_LOGE(TAG, "codex token rejected (401): fill username/password in web admin for auto login");
            goto out;
        }
        ESP_LOGW(TAG, "codex token rejected (401), logging in again");
        if (!crs_login(base, user, pass, buf, HTTP_BUF)) goto out;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "codex fetch failed: %s (status %d)", esp_err_to_name(err), status);
        goto out;
    }

    app_codex_stats_t st;
    if (!app_codex_parse_accounts_json(buf, CODEX_ACCOUNT, &st)) {
        ESP_LOGW(TAG, "codex account '%s' not found / no usage: len=%u", CODEX_ACCOUNT, (unsigned)out_len);
        goto out;
    }
    // 服务器只在账号被使用时刷新 codexUsage；窗口已过期说明期间没用过，额度已重置
    time_t now = time(NULL);
    int used5 = st.have_5h ? pct_round(st.used_5h_pct) : 0;
    int used7 = st.have_7d ? pct_round(st.used_7d_pct) : 0;
    if (st.reset_5h_at > 0 && st.reset_5h_at <= (long long)now) used5 = 0;
    if (st.reset_7d_at > 0 && st.reset_7d_at <= (long long)now) used7 = 0;
    s_usage = (codex_usage_t){
        .valid = 1,
        .remain_5h_pct = 100 - used5, .remain_7d_pct = 100 - used7,
        .reset_5h_at = st.reset_5h_at, .reset_7d_at = st.reset_7d_at,
    };
    lvgl_port_lock(); lv_async_call(usage_async_cb, NULL); lvgl_port_unlock();
    ESP_LOGI(TAG, "codex updated: 5h remain=%d%% 7d remain=%d%%", s_usage.remain_5h_pct, s_usage.remain_7d_pct);
out:
    heap_caps_free(auth);
    heap_caps_free(buf);
}

static void codex_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "codex task started");
    while (1) {
        if (!s_active && !s_refresh_once) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);   // 页面没开 → 挂起
            continue;
        }
        s_refresh_once = false;
        do_refresh();
        TickType_t wait = s_active ? pdMS_TO_TICKS(POLL_MS) : portMAX_DELAY;
        ulTaskNotifyTake(pdTRUE, wait);
    }
}

// page18 LOADED/UNLOADED + 刷新热区 都走这里（在 LVGL 上下文调用）
static void on_active(bool active)
{
    s_active = active;
    if (active) s_refresh_once = true;
    ESP_LOGI(TAG, "codex page active=%d", active ? 1 : 0);
    if (s_task) xTaskNotifyGive(s_task);
}

static void on_config_changed(void)
{
    config_snapshot_refresh();
    // 只在页面打开时才需要立即重抓；平时不抓（页面不可见，也不会创建）
    if (s_active) {
        s_refresh_once = true;
        if (s_task) xTaskNotifyGive(s_task);
    }
}

esp_err_t app_codex_init(void)
{
    s_cfg_lock = xSemaphoreCreateMutex();
    if (!s_cfg_lock) return ESP_ERR_NO_MEM;
    config_snapshot_refresh();

    ui_register_codex_active_cb(on_active);
    // 8KB HTTPS 工作栈放 PSRAM；不在该任务里碰 NVS（用上面的内存快照）
    BaseType_t ret = xTaskCreatePinnedToCoreWithCaps(codex_task, "app_codex", 8192, NULL, 3,
                                                     &s_task, tskNO_AFFINITY, MALLOC_CAP_SPIRAM);
    if (ret != pdPASS) return ESP_ERR_NO_MEM;
    app_config_register_observer(on_config_changed);
    ESP_LOGI(TAG, "codex init");
    return ESP_OK;
}
