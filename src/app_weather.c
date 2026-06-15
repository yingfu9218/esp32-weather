#include "app_weather.h"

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
#include "app_time.h"
#include "app_wifi.h"
#include "ui_data.h"

#define QW_HOST "k636x8g66e.re.qweatherapi.com"
#define QW_KEY  "489dfbdf94604d91a79eadc646757b64"
#define HTTP_BUF 4096
#define WEATHER_TASK_STACK 8192
#define REFRESH_PERIOD_MS (60 * 60 * 1000)

static const char *TAG = "app_weather";
static TaskHandle_t s_task;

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
    app_config_t cfg;
    if (app_config_load(&cfg) != ESP_OK || cfg.weather_region[0] == '\0') {
        ESP_LOGW(TAG, "no region configured, skip");
        return false;
    }
    char *buf = malloc(HTTP_BUF);
    if (!buf) {
        ESP_LOGW(TAG, "weather buffer alloc failed: %u bytes", (unsigned)HTTP_BUF);
        return false;
    }
    ESP_LOGI(TAG, "refresh weather region=%s", cfg.weather_region);
    bool now_ok = fetch_now(cfg.weather_region, buf);
    bool fc_ok = fetch_3d(cfg.weather_region, buf);
    free(buf);
    return now_ok && fc_ok;
}

static void weather_task(void *arg)
{
    (void)arg;
    while (1) {
        bool fetched = do_refresh();
        uint32_t wait_ms = fetched ? REFRESH_PERIOD_MS : 10000;
        ESP_LOGI(TAG, "weather task wait: fetched=%d wait_ms=%u",
                 fetched ? 1 : 0, (unsigned)wait_ms);
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms));
        ESP_LOGI(TAG, "weather task woke");
    }
}

static void on_net(bool connected) { if (connected) app_weather_notify(); }
static void on_config_changed(void) { app_weather_notify(); }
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
     * Keep this stack in internal RAM: do_refresh() reads NVS via app_config_load().
     * NVS flash access temporarily disables cache, so a PSRAM stack can trip
     * esp_task_stack_is_sane_cache_disabled().
     */
    BaseType_t ret = xTaskCreate(weather_task, "app_weather", WEATHER_TASK_STACK, NULL, 3, &s_task);
    if (ret != pdPASS) return ESP_ERR_NO_MEM;

    app_wifi_register_observer(on_net);
    app_time_register_sync_observer(on_time_synced);
    app_config_register_observer(on_config_changed);
    app_weather_notify();
    return ESP_OK;
}
