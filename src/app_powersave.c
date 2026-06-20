#include "app_powersave.h"

#include <stdbool.h>
#include <stdint.h>

#include "app_battery.h"
#include "app_brightness.h"
#include "app_config.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "ui/ui.h"
#include "ui/ui_data.h"

static const char *TAG = "app_powersave";

#define PS_DEFAULT_EN     0
#define PS_DEFAULT_BAT    1
#define PS_DEFAULT_MIN    10
#define PS_POLL_MS        1000
#define PS_TASK_STACK     3072
#define PS_TASK_PRIORITY  1

static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static int s_enabled = PS_DEFAULT_EN;
static int s_battery_only = PS_DEFAULT_BAT;
static int s_minutes = PS_DEFAULT_MIN;
static uint32_t s_last_activity_ms;
static bool s_initialized;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

void app_powersave_notify_activity(void)
{
    uint32_t t = now_ms();
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_last_activity_ms = t;
    if (s_lock) xSemaphoreGive(s_lock);
    /* 诊断：若“无操作”时仍频繁打印，说明有误触发的录音/按键/唤醒在重置计时。*/
    ESP_LOGI(TAG, "activity reset @%us", (unsigned)(t / 1000));
}

/* 在 LVGL 线程把当前配置同步到 page14（开机用）。*/
static void sync_ui(void *user_data)
{
    (void)user_data;
    powersave_t d;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    d.enabled = s_enabled;
    d.battery_only = s_battery_only;
    d.minutes = s_minutes;
    if (s_lock) xSemaphoreGive(s_lock);
    ui_powersave_update(&d);
}

/* page14 交互回调（LVGL 任务上下文）。commit=1 时落盘。*/
static void on_ui_change(int enabled, int battery_only, int minutes, int commit)
{
    if (minutes < 10) minutes = 10;
    if (minutes > 60) minutes = 60;

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_enabled = enabled ? 1 : 0;
    s_battery_only = battery_only ? 1 : 0;
    s_minutes = minutes;
    s_last_activity_ms = now_ms();  /* 改设置视为活动，避免立即息屏 */
    if (s_lock) xSemaphoreGive(s_lock);

    if (commit) {
        esp_err_t err = app_config_save_powersave(enabled, battery_only, minutes);
        if (err != ESP_OK) ESP_LOGW(TAG, "persist failed: %s", esp_err_to_name(err));
    }
}

static void powersave_task(void *arg)
{
    (void)arg;
    uint32_t diag_ms = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(PS_POLL_MS));

        int enabled, battery_only, minutes;
        uint32_t last;
        if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
        enabled = s_enabled;
        battery_only = s_battery_only;
        minutes = s_minutes;
        last = s_last_activity_ms;
        if (s_lock) xSemaphoreGive(s_lock);

        /* 仅在电池模式：USB 供电时不息屏。*/
        bool external = app_battery_on_external_power();
        bool ps_mode = enabled && (battery_only ? !external : true);

        /* 触摸活动用 LVGL 内置计时；录音/唤醒/IO38 用 notify_activity。*/
        lvgl_port_lock();
        uint32_t lv_idle = lv_display_get_inactive_time(NULL);
        lvgl_port_unlock();

        uint32_t since_act = now_ms() - last;
        uint32_t idle = (lv_idle < since_act) ? lv_idle : since_act;
        uint32_t threshold = (uint32_t)minutes * 60u * 1000u;

        /* 诊断：每 30s 打印一次节能判定输入，便于排查“为何不息屏”。*/
        diag_ms += PS_POLL_MS;
        if (diag_ms >= 30000) {
            diag_ms = 0;
            ESP_LOGI(TAG,
                     "diag en=%d bat_only=%d external=%d ps_mode=%d "
                     "lv_idle=%us since_act=%us idle=%us thr=%us screen_on=%d",
                     enabled, battery_only, external ? 1 : 0, ps_mode ? 1 : 0,
                     (unsigned)(lv_idle / 1000), (unsigned)(since_act / 1000),
                     (unsigned)(idle / 1000), (unsigned)(threshold / 1000),
                     app_brightness_screen_is_on() ? 1 : 0);
        }

        if (!ps_mode) continue;

        if (idle >= threshold && app_brightness_screen_is_on()) {
            ESP_LOGI(TAG, "idle %ums >= %ums, enter powersave (screen off)",
                     (unsigned)idle, (unsigned)threshold);
            app_brightness_screen_off();
        }
    }
}

esp_err_t app_powersave_init(void)
{
    if (s_initialized) return ESP_OK;

    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;

    s_enabled = PS_DEFAULT_EN;
    s_battery_only = PS_DEFAULT_BAT;
    s_minutes = PS_DEFAULT_MIN;
    app_config_load_powersave(&s_enabled, &s_battery_only, &s_minutes);
    s_last_activity_ms = now_ms();

    ui_register_powersave_cb(on_ui_change);

    lvgl_port_lock();
    lv_async_call(sync_ui, NULL);
    lvgl_port_unlock();

    /* 任务栈放 PSRAM：内部 DRAM 紧张，放内部会挤垮 websocket/WiFi 任务创建
     * （表现为录音永远 "websocket not ready"）。本任务不写 flash、不在 cache
     * 关闭时运行，放 PSRAM 安全。*/
    BaseType_t ret = xTaskCreatePinnedToCoreWithCaps(
        powersave_task, "powersave", PS_TASK_STACK, NULL, PS_TASK_PRIORITY,
        &s_task, tskNO_AFFINITY, MALLOC_CAP_SPIRAM);
    if (ret != pdPASS) return ESP_ERR_NO_MEM;

    s_initialized = true;
    ESP_LOGI(TAG, "powersave init: en=%d bat=%d min=%d",
             s_enabled, s_battery_only, s_minutes);
    return ESP_OK;
}
