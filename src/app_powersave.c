#include "app_powersave.h"

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "app_aht20.h"
#include "app_battery.h"
#include "app_time.h"
#include "app_brightness.h"
#include "app_config.h"
#include "app_weather.h"
#include "app_wifi.h"
#include "app_xiaozhi.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_pm.h"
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
#define PS_DEFAULT_SCH_EN 0
#define PS_DEFAULT_SCH_H  23
#define PS_DEFAULT_SCH_M  0
#define PS_POLL_MS        1000
#define PS_POLL_SLEEP_MS  3000   /* 睡眠态降频轮询：状态变化都有 notify 叫醒，轮询只兜底 USB 插拔检测 */
#define PS_TASK_STACK     8192   /* enter/exit_low_power 调多个服务+LVGL 接口，留足栈；放 PSRAM 不占内部 RAM */
#define PS_TASK_PRIORITY  1

static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_state_lock;   /* 串行化 enter_low_power/exit_low_power */
static TaskHandle_t s_task;
static volatile bool s_sleeping;         /* 是否已进入低功耗（息屏+停外设）*/
static int s_enabled = PS_DEFAULT_EN;
static int s_battery_only = PS_DEFAULT_BAT;
static int s_minutes = PS_DEFAULT_MIN;
static int s_sched_enabled = PS_DEFAULT_SCH_EN;
static int s_sched_hour = PS_DEFAULT_SCH_H;
static int s_sched_min = PS_DEFAULT_SCH_M;
static int s_sched_last_day = -1;       /* 上次定时息屏检查命中的日期 key，防同一天重复触发 */
static uint32_t s_last_activity_ms;
static bool s_initialized;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* PM 锁：亮屏活动期持有 → 钉死 160MHz + 禁 light-sleep（等同未开 PM 的行为，
 * 保证录音/小智 ws/唤醒词时序不被调频或休眠打断）；仅 enter_low_power 释放，
 * 让 DFS+light-sleep 真正生效。esp_pm_configure 把 light_sleep_enable 设 true 只是
 * “允许”，是否休眠由这两把锁闸门控制。*/
static esp_pm_lock_handle_t s_pm_lock_freq;   /* ESP_PM_CPU_FREQ_MAX */
static esp_pm_lock_handle_t s_pm_lock_nols;   /* ESP_PM_NO_LIGHT_SLEEP */
static esp_pm_lock_handle_t s_audio_lock_freq;
static esp_pm_lock_handle_t s_audio_lock_nols;
static bool s_pm_held;                         /* 当前是否持锁（亮屏态）*/
static bool s_audio_pm_held;

/* 开启动态调频(DFS)+ 自动 light-sleep，但用锁把节能限定在息屏窗口。需配套
 * CONFIG_PM_ENABLE + CONFIG_FREERTOS_USE_TICKLESS_IDLE(见 sdkconfig)；未开这两个
 * 宏时 esp_pm_configure 返回 NOT_SUPPORTED，仅日志告警、不影响启动。
 * 注意：LVGL 已改按需 tick、息屏降到 5Hz，否则周期定时器会每 2ms 打断 light-sleep。*/
static void configure_pm(void)
{
    esp_pm_config_t cfg = {
        .max_freq_mhz = 160,        /* 常规亮屏态保持原 160MHz 策略 */
        .min_freq_mhz = 40,         /* XTAL 频率，空闲时降到此 */
        .light_sleep_enable = true, /* 允许 light-sleep；实际由 PM 锁闸门控制 */
    };
    esp_err_t err = esp_pm_configure(&cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_pm_configure failed: %s (PM_ENABLE/TICKLESS 未开?)",
                 esp_err_to_name(err));
        return;
    }
    /* 创建并立即持锁：开机即亮屏态，节能默认不介入。*/
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "ps_freq", &s_pm_lock_freq) != ESP_OK ||
        esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "ps_nols", &s_pm_lock_nols) != ESP_OK ||
        esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "audio_freq", &s_audio_lock_freq) != ESP_OK ||
        esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "audio_nols", &s_audio_lock_nols) != ESP_OK) {
        ESP_LOGW(TAG, "esp_pm_lock_create failed; PM 节能闸门不可用");
        return;
    }
    esp_pm_lock_acquire(s_pm_lock_freq);
    esp_pm_lock_acquire(s_pm_lock_nols);
    s_pm_held = true;
    ESP_LOGI(TAG, "pm: DFS 40-160MHz + light-sleep ready (锁定中，仅息屏放行)");
}

void app_powersave_set_audio_playback(int active)
{
    if (!s_state_lock || !s_audio_lock_freq || !s_audio_lock_nols) return;
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    if (active && !s_audio_pm_held) {
        esp_pm_config_t cfg = {
            .max_freq_mhz = 240,
            .min_freq_mhz = 40,
            .light_sleep_enable = true,
        };
        if (esp_pm_configure(&cfg) == ESP_OK) {
            esp_pm_lock_acquire(s_audio_lock_freq);
            esp_pm_lock_acquire(s_audio_lock_nols);
            s_audio_pm_held = true;
            ESP_LOGI(TAG, "audio performance mode: 240MHz");
        }
    } else if (!active && s_audio_pm_held) {
        esp_pm_lock_release(s_audio_lock_nols);
        esp_pm_lock_release(s_audio_lock_freq);
        s_audio_pm_held = false;
        esp_pm_config_t cfg = {
            .max_freq_mhz = 160,
            .min_freq_mhz = 40,
            .light_sleep_enable = true,
        };
        esp_pm_configure(&cfg);
        ESP_LOGI(TAG, "audio performance mode: off");
    }
    xSemaphoreGive(s_state_lock);
}

/* allow=true：放行节能（释放锁→DFS+light-sleep 生效），enter_low_power 调用。
 * allow=false：钉死满速禁休眠（取锁），exit_low_power 调用。串行于 s_state_lock，
 * 与 s_sleeping 状态严格交替，acquire/release 自然配平。*/
static void pm_allow_lowpower(bool allow)
{
    if (!s_pm_lock_freq || !s_pm_lock_nols) return;   /* PM 不可用：直接跳过 */
    if (allow && s_pm_held) {
        esp_pm_lock_release(s_pm_lock_nols);
        esp_pm_lock_release(s_pm_lock_freq);
        s_pm_held = false;
        ESP_LOGI(TAG, "pm: 放行低功耗（DFS+light-sleep 生效）");
    } else if (!allow && !s_pm_held) {
        esp_pm_lock_acquire(s_pm_lock_freq);
        esp_pm_lock_acquire(s_pm_lock_nols);
        s_pm_held = true;
        ESP_LOGI(TAG, "pm: 锁定满速（退出低功耗）");
    }
}

void app_powersave_notify_activity(void)
{
    uint32_t t = now_ms();
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_last_activity_ms = t;
    if (s_lock) xSemaphoreGive(s_lock);
    /* 立即叫醒 powersave_task 重新评估状态：按键唤醒走 toggle_screen→本函数，
     * notify 让 exit_low_power 在毫秒级触发，而不是等下一个轮询周期（睡眠态
     * 轮询已放宽到 3s，没有这个 notify 唤醒会明显变慢）。*/
    if (s_task) xTaskNotifyGive(s_task);
    /* 诊断：若“无操作”时仍频繁打印，说明有误触发的录音/按键/唤醒在重置计时。*/
    ESP_LOGI(TAG, "activity reset @%us", (unsigned)(t / 1000));
}

void app_powersave_get_sched_off(int *enabled, int *hour, int *minute)
{
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    if (enabled) *enabled = s_sched_enabled;
    if (hour) *hour = s_sched_hour;
    if (minute) *minute = s_sched_min;
    if (s_lock) xSemaphoreGive(s_lock);
}

void app_powersave_set_sched_off(int enabled, int hour, int minute)
{
    int en = enabled ? 1 : 0;
    if (hour < 0 || hour > 23) hour = PS_DEFAULT_SCH_H;
    if (minute < 0 || minute > 59) minute = PS_DEFAULT_SCH_M;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = (en != s_sched_enabled) || (hour != s_sched_hour) || (minute != s_sched_min);
    s_sched_enabled = en;
    s_sched_hour = hour;
    s_sched_min = minute;
    if (changed) s_sched_last_day = -1;  /* 仅在定时参数变化时重置当天触发记录 */
    if (s_lock) xSemaphoreGive(s_lock);
    if (s_task) xTaskNotifyGive(s_task);
    ESP_LOGI(TAG, "sched_off updated: en=%d time=%02d:%02d", en, hour, minute);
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
    if (minutes < 1) minutes = 1;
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

/* 进入低功耗：息屏后停掉非必要外设/服务，真正省电。背光已由 app_brightness_screen_off 关。
 * 顺序：先停唤醒词（最大耗电源）、WiFi 降功耗、停后台任务，最后协作式停 LVGL+关面板。*/
static void enter_low_power(void)
{
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    if (s_sleeping || app_brightness_screen_is_on()) {
        xSemaphoreGive(s_state_lock); return;   /* 重入保护：已进入或中途亮屏则反悔 */
    }
    s_sleeping = true;
    xSemaphoreGive(s_state_lock);
    ESP_LOGI(TAG, "enter low-power");

    app_xiaozhi_wake_pause();       /* 1. 停唤醒词（wake_task 异步释放 mic+模型，零竞态）*/
    app_xiaozhi_set_suspended(true);/* 2. 断开小智 ws——息屏后最大的 RF 耗电项（5s 心跳）*/
    app_time_set_paused(true);      /* 3. 停 1Hz 时钟刷新（屏黑着没人看）*/
    app_wifi_set_powersave(true);   /* 4. PS_MAX_MODEM（ws 已断，无入站时延要求）*/
    app_aht20_set_paused(true);     /* 5. 停温湿度采样 */
    app_weather_set_paused(true);   /* 6. 停天气刷新 */
    lvgl_port_suspend();            /* 7. 协作式停 LVGL(降到 1Hz) + 关显示面板 */
    pm_allow_lowpower(true);        /* 8. 最后放行 DFS+light-sleep（前面外设全部静默后才降功耗）*/
}

/* 退出低功耗：唤醒后逆序无损恢复。亮屏入口都已调 app_brightness_screen_on，
 * powersave_task 下一轮检测到 screen_on 触发本函数。*/
static void exit_low_power(void)
{
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    if (!s_sleeping) { xSemaphoreGive(s_state_lock); return; }
    s_sleeping = false;
    xSemaphoreGive(s_state_lock);
    ESP_LOGI(TAG, "exit low-power");

    pm_allow_lowpower(false);        /* 0. 先钉死满速禁休眠，再恢复各外设（避免恢复期被降频/休眠打断）*/
    lvgl_port_resume();              /* 1. 重初始化面板 + 刷整帧 + 开显示（期间背光被压灭）*/
    if (app_brightness_screen_is_on()) {
        app_brightness_screen_on();  /*    画面就绪后再渐亮背光（幂等，按当前亮度）*/
    }
    app_time_set_paused(false);      /* 2. 恢复时钟（notify 立即刷，亮屏即是准点）*/
    app_aht20_set_paused(false);     /* 3. 恢复温湿度 */

    /* 错峰：背光渐亮+面板上电已在拉电流，WiFi 退省电、天气 HTTPS 重抓、ws TLS 重连
     * 都是 100mA 级的突发。同一毫秒叠加会把电池内阻大/电量低的供电拉穿 brownout
     * 阈值，表现为唤醒后白屏（面板未重初始化而背光已亮）+ USB 掉线的复位循环，
     * 只能拔电恢复。分三批、每批间隔 400ms，让电压在前一批后先回稳。*/
    vTaskDelay(pdMS_TO_TICKS(400));
    app_wifi_set_powersave(false);   /* 4. PS_NONE */
    vTaskDelay(pdMS_TO_TICKS(400));
    app_weather_set_paused(false);   /* 5. 恢复天气（内部 notify 立即重抓）*/
    app_xiaozhi_set_suspended(false);/* 6. 重连小智 ws（直连端点，亚秒~3s 恢复）*/
    app_xiaozhi_wake_resume();       /* 7. 恢复唤醒词（wake_task 内部再晚 500ms 建模型）*/
}

static void powersave_task(void *arg)
{
    (void)arg;
    uint32_t diag_ms = 0;
    for (;;) {
        /* 亮屏 1s 轮询；睡眠态放宽到 3s 少醒 2/3——notify_activity 会即时叫醒，
         * 轮询只负责 USB 插拔这类无事件源的状态检测。*/
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(s_sleeping ? PS_POLL_SLEEP_MS
                                                          : PS_POLL_MS));

        int enabled, battery_only, minutes;
        int sched_en, sched_h, sched_m;
        uint32_t last;
        if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
        enabled = s_enabled;
        battery_only = s_battery_only;
        minutes = s_minutes;
        sched_en = s_sched_enabled;
        sched_h = s_sched_hour;
        sched_m = s_sched_min;
        last = s_last_activity_ms;
        if (s_lock) xSemaphoreGive(s_lock);

        /* 每日定时息屏：独立于空闲节能与供电模式，到点仅触发一次。
         * 若当时屏幕已处于息屏状态则不触发；后续手动按息屏键唤醒后当天也不再重复触发。*/
        if (sched_en && app_time_is_synced()) {
            time_t now = time(NULL);
            struct tm tm;
            localtime_r(&now, &tm);
            int day_key = (tm.tm_year + 1900) * 1000 + tm.tm_yday;
            if (tm.tm_hour == sched_h && tm.tm_min == sched_m && s_sched_last_day != day_key) {
                s_sched_last_day = day_key;
                if (app_brightness_screen_is_on()) {
                    ESP_LOGI(TAG, "scheduled screen off triggered at %02d:%02d", sched_h, sched_m);
                    app_brightness_screen_off();
                    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
                    s_last_activity_ms = now_ms();
                    if (s_lock) xSemaphoreGive(s_lock);
                } else {
                    ESP_LOGI(TAG, "scheduled screen off skipped at %02d:%02d (already off)",
                             sched_h, sched_m);
                }
            }
        }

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

        if (!ps_mode) {
            /* 节能被关（用户关开关 / 切非电池模式）：退出已进入的低功耗。*/
            if (s_sleeping) exit_low_power();
            continue;
        }

        if (idle >= threshold && app_brightness_screen_is_on()) {
            ESP_LOGI(TAG, "idle %ums >= %ums, enter powersave (screen off)",
                     (unsigned)idle, (unsigned)threshold);
            app_brightness_screen_off();
        }

        /* 低功耗状态机：唯一判据是屏幕开关。息屏→停外设，亮屏→无损恢复。*/
        if (!app_brightness_screen_is_on() && !s_sleeping) {
            enter_low_power();
        } else if (app_brightness_screen_is_on() && s_sleeping) {
            exit_low_power();
        }
    }
}

esp_err_t app_powersave_init(void)
{
    if (s_initialized) return ESP_OK;

    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;
    s_state_lock = xSemaphoreCreateMutex();
    if (!s_state_lock) return ESP_ERR_NO_MEM;

    configure_pm();

    s_enabled = PS_DEFAULT_EN;
    s_battery_only = PS_DEFAULT_BAT;
    s_minutes = PS_DEFAULT_MIN;
    app_config_load_powersave(&s_enabled, &s_battery_only, &s_minutes);

    s_sched_enabled = PS_DEFAULT_SCH_EN;
    s_sched_hour = PS_DEFAULT_SCH_H;
    s_sched_min = PS_DEFAULT_SCH_M;
    s_sched_last_day = -1;
    app_config_load_sched_off(&s_sched_enabled, &s_sched_hour, &s_sched_min);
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
    ESP_LOGI(TAG, "powersave init: en=%d bat=%d min=%d sched_off=%d(%02d:%02d)",
             s_enabled, s_battery_only, s_minutes,
             s_sched_enabled, s_sched_hour, s_sched_min);
    return ESP_OK;
}
