#include "app_weather.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "app_config.h"
#include "app_http.h"
#include "app_time.h"
#include "app_wifi.h"
#include "ui_data.h"

#define QW_HOST "k636x8g66e.re.qweatherapi.com"
#define QW_KEY  "489dfbdf94604d91a79eadc646757b64"
#define HTTP_BUF 4096
/* HTTPS 抓取(TLS 握手)+cJSON 解析较吃栈，8192 会在首次抓取时栈溢出。
 * 仿 app_claude：用 region 快照避免 do_refresh 期间访问 NVS，从而把任务栈放
 * PSRAM 并给足空间，既不占稀缺的内部 DRAM 又彻底避免溢出。*/
#define WEATHER_TASK_STACK 16384
#define REFRESH_PERIOD_MS (60 * 60 * 1000)

static const char *TAG = "app_weather";
static TaskHandle_t s_task;
static volatile bool s_paused;   /* 节能息屏：跳过天气刷新 */

/* region 快照（NVS 在内部读取并缓存；weather 任务在 PSRAM 栈上只读快照，
 * 不直接访问 NVS/flash，避免 cache 关闭期间访问 PSRAM 栈）。*/
static char s_region[32];
static SemaphoreHandle_t s_region_lock;

static void region_cache_reload(void)
{
    app_config_t cfg;
    if (app_config_load(&cfg) != ESP_OK) return;
    if (s_region_lock) xSemaphoreTake(s_region_lock, portMAX_DELAY);
    strncpy(s_region, cfg.weather_region, sizeof(s_region) - 1);
    s_region[sizeof(s_region) - 1] = '\0';
    if (s_region_lock) xSemaphoreGive(s_region_lock);
}

// QWeather 图标码 → weather_icon_t
static weather_icon_t map_icon(int code)
{
    if (code == 100 || code == 150) return WX_SUNNY;
    if ((code >= 101 && code <= 103) || (code >= 151 && code <= 153)) return WX_PARTLY;
    if (code == 104) return WX_CLOUDY;
    if (code >= 302 && code <= 304) return WX_THUNDER;
    if (code >= 300 && code <= 399) return WX_RAIN;
    if (code >= 400 && code <= 499) return WX_SNOW;
    if (code >= 500 && code <= 515) return WX_CLOUDY;
    return WX_PARTLY;
}

// ---- 落 UI（在 LVGL 上下文执行）----
static char s_now_text[16];
static weather_icon_t s_now_icon;
static int s_now_outdoor_temperature;
static forecast_data_t s_fc;

static void now_async_cb(void *a) { (void)a; ui_clock_weather_update(s_now_text, s_now_icon, s_now_outdoor_temperature); }
static void fc_async_cb(void *a)  { (void)a; ui_forecast_update(&s_fc); }

static void push_now(const char *text, weather_icon_t icon, int outdoor_temperature)
{
    strncpy(s_now_text, text, sizeof(s_now_text) - 1);
    s_now_text[sizeof(s_now_text) - 1] = '\0';
    s_now_icon = icon;
    s_now_outdoor_temperature = outdoor_temperature;
    lvgl_port_lock(); lv_async_call(now_async_cb, NULL); lvgl_port_unlock();
}

static void push_forecast(void)
{
    lvgl_port_lock(); lv_async_call(fc_async_cb, NULL); lvgl_port_unlock();
}

static const char *jstr(const cJSON *o, const char *k)
{
    const cJSON *it = cJSON_GetObjectItem(o, k);
    return (it && cJSON_IsString(it) && it->valuestring) ? it->valuestring : "";
}

static bool fetch_now(const char *region, char *buf)
{
    char url[160];
    snprintf(url, sizeof(url), "https://%s/v7/weather/now?location=%s", QW_HOST, region);
    esp_err_t err = app_http_fetch(url, false, "X-QW-Api-Key", QW_KEY, NULL, buf, HTTP_BUF, NULL);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "weather now fetch failed: %s", esp_err_to_name(err));
        return false;
    }
    cJSON *root = cJSON_Parse(buf);
    const cJSON *now = root ? cJSON_GetObjectItem(root, "now") : NULL;
    bool ok = false;
    if (now) {
        int code = atoi(jstr(now, "icon"));
        int outdoor_temperature = atoi(jstr(now, "temp"));
        push_now(jstr(now, "text"), map_icon(code), outdoor_temperature);
        ESP_LOGI(TAG, "weather now updated: %s icon=%d temp=%d", jstr(now, "text"), code, outdoor_temperature);
        ok = true;
    } else {
        ESP_LOGW(TAG, "weather now parse failed");
    }
    cJSON_Delete(root);
    return ok;
}

static bool fetch_3d(const char *region, char *buf)
{
    char url[160];
    snprintf(url, sizeof(url), "https://%s/v7/weather/3d?location=%s", QW_HOST, region);
    esp_err_t err = app_http_fetch(url, false, "X-QW-Api-Key", QW_KEY, NULL, buf, HTTP_BUF, NULL);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "weather 3d fetch failed: %s", esp_err_to_name(err));
        return false;
    }
    cJSON *root = cJSON_Parse(buf);
    const cJSON *daily = root ? cJSON_GetObjectItem(root, "daily") : NULL;
    bool ok = false;
    if (cJSON_IsArray(daily)) {
        const char *names[3] = {"今天", "明天", "后天"};
        for (int i = 0; i < 3; i++) {
            const cJSON *d = cJSON_GetArrayItem(daily, i);
            if (!d) break;
            forecast_day_t *x = &s_fc.day[i];
            const char *fx = jstr(d, "fxDate");  // YYYY-MM-DD
            if (strlen(fx) >= 10) snprintf(x->date, sizeof(x->date), "%c%c/%c%c", fx[5], fx[6], fx[8], fx[9]);
            else x->date[0] = '\0';
            strncpy(x->dayname, names[i], sizeof(x->dayname) - 1);
            strncpy(x->weather, jstr(d, "textDay"), sizeof(x->weather) - 1);
            x->icon = map_icon(atoi(jstr(d, "iconDay")));
            snprintf(x->temp_range, sizeof(x->temp_range), "%s°C / %s°C", jstr(d, "tempMax"), jstr(d, "tempMin"));
            snprintf(x->humidity, sizeof(x->humidity), "%s%%", jstr(d, "humidity"));
        }
        push_forecast();
        ESP_LOGI(TAG, "weather forecast updated for region %s", region);
        ok = true;
    } else {
        ESP_LOGW(TAG, "weather 3d parse failed");
    }
    cJSON_Delete(root);
    return ok;
}

static bool do_refresh(void)
{
    if (!app_wifi_is_connected()) {
        ESP_LOGW(TAG, "wifi not connected, skip weather refresh");
        return false;
    }
    if (!app_time_is_synced()) {
        ESP_LOGW(TAG, "time not synced, skip weather refresh");
        return false;
    }
    char region[32];
    if (s_region_lock) xSemaphoreTake(s_region_lock, portMAX_DELAY);
    strncpy(region, s_region, sizeof(region) - 1);
    region[sizeof(region) - 1] = '\0';
    if (s_region_lock) xSemaphoreGive(s_region_lock);
    if (region[0] == '\0') {
        ESP_LOGW(TAG, "no region configured, skip");
        return false;
    }
    char *buf = malloc(HTTP_BUF);
    if (!buf) {
        ESP_LOGW(TAG, "weather buffer alloc failed: %u bytes", (unsigned)HTTP_BUF);
        return false;
    }
    ESP_LOGI(TAG, "refresh weather region=%s", region);
    bool now_ok = fetch_now(region, buf);
    bool fc_ok = fetch_3d(region, buf);
    free(buf);
    return now_ok && fc_ok;
}

void app_weather_set_paused(bool paused)
{
    s_paused = paused;
    if (!paused) app_weather_notify();   /* 解除暂停时立即重抓一次 */
}

static void weather_task(void *arg)
{
    (void)arg;
    while (1) {
        if (s_paused) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(REFRESH_PERIOD_MS));
            continue;
        }
        bool fetched = do_refresh();
        uint32_t wait_ms = fetched ? REFRESH_PERIOD_MS : 10000;
        ESP_LOGI(TAG, "weather task wait: fetched=%d wait_ms=%u",
                 fetched ? 1 : 0, (unsigned)wait_ms);
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms));
        ESP_LOGI(TAG, "weather task woke");
    }
}

static void on_net(bool connected) { if (connected) app_weather_notify(); }
static void on_config_changed(void) { region_cache_reload(); app_weather_notify(); }
static void on_time_synced(void) { app_weather_notify(); }

void app_weather_notify(void)
{
    if (s_task) {
        ESP_LOGI(TAG, "notify weather task");
        xTaskNotifyGive(s_task);
    } else {
        ESP_LOGW(TAG, "weather task not ready, notify ignored");
    }
}

esp_err_t app_weather_init(void)
{
    /*
     * 任务栈放 PSRAM（省内部 DRAM）：do_refresh() 不再访问 NVS，改用 s_region
     * 快照，故 cache 关闭期间不会访问本任务的 PSRAM 栈，安全（同 app_claude）。
     */
    if (!s_region_lock) s_region_lock = xSemaphoreCreateMutex();
    region_cache_reload();  /* 在内部上下文先读一次 NVS 缓存 region */
    BaseType_t ret = xTaskCreatePinnedToCoreWithCaps(weather_task, "app_weather",
                                                     WEATHER_TASK_STACK, NULL, 3,
                                                     &s_task, tskNO_AFFINITY,
                                                     MALLOC_CAP_SPIRAM);
    if (ret != pdPASS) return ESP_ERR_NO_MEM;

    app_wifi_register_observer(on_net);
    app_time_register_sync_observer(on_time_synced);
    app_config_register_observer(on_config_changed);
    app_weather_notify();
    return ESP_OK;
}
