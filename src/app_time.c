#include "app_time.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "app_wifi.h"
#include "ui_data.h"

static const char *TAG = "app_time";
static bool s_sntp_started;

static const char *const WEEKDAYS[7] = {
    "星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"
};

typedef struct { char date[48]; char week[16]; char tstr[16]; } time_strs_t;
static time_strs_t s_strs;

static void time_async_cb(void *arg)
{
    (void)arg;
    ui_clock_time_update(s_strs.date, s_strs.week, s_strs.tstr);
}

static void start_sntp_once(bool connected)
{
    if (!connected || s_sntp_started) return;
    s_sntp_started = true;
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
    esp_netif_sntp_init(&cfg);
    setenv("TZ", "CST-8", 1);
    tzset();
    if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000)) != ESP_OK) {
        ESP_LOGW(TAG, "SNTP sync timeout (will keep retrying in bg)");
    } else {
        ESP_LOGI(TAG, "SNTP synced");
    }
}

static void time_task(void *arg)
{
    (void)arg;
    while (1) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        snprintf(s_strs.date, sizeof(s_strs.date), "%d年%d月%d日",
                 tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
        strncpy(s_strs.week, WEEKDAYS[tm.tm_wday % 7], sizeof(s_strs.week) - 1);
        snprintf(s_strs.tstr, sizeof(s_strs.tstr), "%02d:%02d:%02d",
                 tm.tm_hour, tm.tm_min, tm.tm_sec);
        lvgl_port_lock();
        lv_async_call(time_async_cb, NULL);
        lvgl_port_unlock();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

esp_err_t app_time_init(void)
{
    app_wifi_register_observer(start_sntp_once);
    if (app_wifi_is_connected()) start_sntp_once(true);
    BaseType_t ret = xTaskCreate(time_task, "app_time", 4096, NULL, 2, NULL);
    return ret == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
