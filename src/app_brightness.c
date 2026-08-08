#include "app_brightness.h"

#include <stdbool.h>

#include "app_config.h"
#include "bsp_backlight.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "ui.h"
#include "ui_data.h"

#define BR_DEFAULT_LEVEL 80
#define BR_DEFAULT_AUTO  0

static const char *TAG = "app_brightness";
static int s_level = BR_DEFAULT_LEVEL;
static int s_auto = BR_DEFAULT_AUTO;
static bool s_screen_on = true;
static SemaphoreHandle_t s_lock;

/* 在 LVGL 线程把当前亮度/自动开关同步到 page8（开机用）。*/
static void push_ui_cb(void *arg)
{
    (void)arg;
    brightness_t d = {s_level, s_auto};
    ui_brightness_update(&d);
}

/* page8 交互回调（在 LVGL 任务上下文执行）。
 * commit=0：拖动中，仅实时调光；commit=1：松手/切换开关，落盘保存。*/
static void on_ui_change(int level, int auto_brightness, int commit)
{
    bool screen_on;

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_level = level;
    s_auto = auto_brightness;
    screen_on = s_screen_on;
    if (s_lock) xSemaphoreGive(s_lock);

    if (screen_on) {
        bsp_backlight_set(level);
    } else {
        bsp_backlight_off();
    }
    if (commit) {
        esp_err_t err = app_config_save_brightness(level, auto_brightness);
        if (err != ESP_OK) ESP_LOGW(TAG, "persist failed: %s", esp_err_to_name(err));
    }
}

/* 设置屏幕开/关并应用背光；返回最终状态。on<0 表示取反（toggle）。*/
static void apply_screen(int on)
{
    bool screen_on;
    int level;

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_screen_on = (on < 0) ? !s_screen_on : (on != 0);
    screen_on = s_screen_on;
    level = s_level;
    if (s_lock) xSemaphoreGive(s_lock);

    if (screen_on) {
        /* 亮屏走 150ms 渐亮而非瞬时满占空比：息屏唤醒瞬间面板上电、WiFi 退省电
         * 已在拉电流，背光阶跃叠上去在电池内阻大时可能把电压拉穿 brownout 阈值
         * （表现为按键唤醒偶发重启）。渐亮摊平这一级阶跃；page8 滑块调光仍走
         * bsp_backlight_set 瞬时路径，手感不变。*/
        bsp_backlight_ramp(level, 150);
    } else {
        bsp_backlight_off();
    }
    ESP_LOGI(TAG, "screen %s", screen_on ? "on" : "off");
}

void app_brightness_toggle_screen(void)
{
    apply_screen(-1);
}

void app_brightness_screen_on(void)
{
    apply_screen(1);
}

void app_brightness_screen_off(void)
{
    apply_screen(0);
}

bool app_brightness_screen_is_on(void)
{
    bool screen_on;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    screen_on = s_screen_on;
    if (s_lock) xSemaphoreGive(s_lock);
    return screen_on;
}

esp_err_t app_brightness_init(void)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
        if (!s_lock) return ESP_ERR_NO_MEM;
    }

    s_level = BR_DEFAULT_LEVEL;
    s_auto = BR_DEFAULT_AUTO;
    s_screen_on = true;
    app_config_load_brightness(&s_level, &s_auto);  /* 有存档则覆盖默认 */

    bsp_backlight_set(s_level);                      /* 应用到硬件背光 */
    ui_register_brightness_cb(on_ui_change);         /* 注册交互回调 */

    /* 把存档值同步到 page8 滑块/开关（lv_slider_set_value 不会触发事件，无回写循环）。*/
    lvgl_port_lock();
    lv_async_call(push_ui_cb, NULL);
    lvgl_port_unlock();

    ESP_LOGI(TAG, "brightness init: level=%d auto=%d", s_level, s_auto);
    return ESP_OK;
}
