#include "app_time.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_check.h"
#include "esp_heap_caps.h"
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
static bool s_time_synced;
static TaskHandle_t s_sntp_task;

#define TIME_MAX_OBSERVERS 4
static void (*s_sync_observers[TIME_MAX_OBSERVERS])(void);
static int s_sync_observer_count;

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

static void notify_sync_observers(void)
{
    for (int i = 0; i < s_sync_observer_count; i++) {
        if (s_sync_observers[i]) s_sync_observers[i]();
    }
}

static void mark_time_synced(void)
{
    if (s_time_synced) return;
    s_time_synced = true;
    ESP_LOGI(TAG, "time synced");
    notify_sync_observers();
}

static void sntp_task(void *arg)
{
    (void)arg;
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
    esp_netif_sntp_init(&cfg);
    setenv("TZ", "CST-8", 1);
    tzset();
    if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000)) != ESP_OK) {
        ESP_LOGW(TAG, "SNTP sync timeout (will keep retrying in bg)");
    } else {
        mark_time_synced();
    }
    s_sntp_task = NULL;
    vTaskDelete(NULL);
}

static void start_sntp_once(bool connected)
{
    BaseType_t ret;
    if (!connected || s_sntp_started) return;
    s_sntp_started = true;
    ret = xTaskCreatePinnedToCoreWithCaps(sntp_task, "app_sntp", 3072, NULL, 2,
                                          &s_sntp_task, tskNO_AFFINITY,
                                          MALLOC_CAP_SPIRAM);
    if (ret != pdPASS) {
        s_sntp_started = false;
        ESP_LOGW(TAG, "SNTP task create failed");
    }
}

static TaskHandle_t s_time_task_handle;
static volatile bool s_paused;

/* 节能息屏暂停时钟刷新：屏黑着没人看时间，每秒格式化字符串 + 打 LVGL 锁 +
 * lv_async_call 纯属把芯片从 light-sleep 里拽醒。恢复时 notify 立即刷一次，
 * 唤醒瞬间时间就是准的，不会显示旧值。*/
void app_time_set_paused(bool paused)
{
    s_paused = paused;
    if (!paused && s_time_task_handle) xTaskNotifyGive(s_time_task_handle);
}

static void time_task(void *arg)
{
    (void)arg;
    while (1) {
        if (s_paused) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(30000));
            continue;
        }
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        if (!s_time_synced && tm.tm_year + 1900 >= 2024) {
            mark_time_synced();
        }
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
    BaseType_t ret = xTaskCreatePinnedToCoreWithCaps(time_task, "app_time", 3072, NULL, 2,
                                                     &s_time_task_handle, tskNO_AFFINITY,
                                                     MALLOC_CAP_SPIRAM);
    return ret == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

bool app_time_is_synced(void)
{
    return s_time_synced;
}

void app_time_register_sync_observer(void (*cb)(void))
{
    if (cb && s_sync_observer_count < TIME_MAX_OBSERVERS) {
        s_sync_observers[s_sync_observer_count++] = cb;
        if (s_time_synced) cb();
    }
}

void app_time_now_hhmm(char *buf, size_t len)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(buf, len, "%H:%M", &tm);
}
