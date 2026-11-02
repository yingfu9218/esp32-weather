#include "bsp_backlight.h"

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_log.h"

#define BL_PIN          7
#define BL_LEDC_MODE    LEDC_LOW_SPEED_MODE   /* ESP32-S3 仅低速组 */
#define BL_LEDC_TIMER   LEDC_TIMER_0
#define BL_LEDC_CHANNEL LEDC_CHANNEL_0
#define BL_LEDC_RES     LEDC_TIMER_10_BIT     /* 0-1023 */
#define BL_LEDC_FREQ    5000                  /* 5kHz，远高于可见闪烁 */
#define BL_DUTY_MAX     1023

#define BL_LEVEL_MIN    5
#define BL_LEVEL_MAX    100
#define BL_LEVEL_DEFAULT 80

static const char *TAG = "bsp_backlight";
static bool s_ready;
static bool s_fade_ready;   /* ledc_fade_func_install 成功；失败则 ramp 退化为瞬时 */

static int clamp_level(int level)
{
    if (level < BL_LEVEL_MIN) level = BL_LEVEL_MIN;
    if (level > BL_LEVEL_MAX) level = BL_LEVEL_MAX;
    return level;
}

/* 若有 NO_WAIT fade 尚在进行，先停掉。否则随后的 ledc_set_duty 会被仍在跑的
 * fade ISR 覆盖——典型触发：150ms 渐亮没走完用户又按键息屏，背光置 0 后又爬
 * 回来。ledc_fade_stop 的文档明确：想在 fade 进行中改固定占空比，先调它。*/
static void fade_abort(void)
{
    if (s_fade_ready) ledc_fade_stop(BL_LEDC_MODE, BL_LEDC_CHANNEL);
}

void bsp_backlight_set(int level)
{
    if (!s_ready) return;
    fade_abort();
    level = clamp_level(level);
    uint32_t duty = (uint32_t)level * BL_DUTY_MAX / BL_LEVEL_MAX;
    ledc_set_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL, duty);
    ledc_update_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL);
}

void bsp_backlight_ramp(int level, int ramp_ms)
{
    if (!s_ready) return;
    if (!s_fade_ready || ramp_ms <= 0) {
        bsp_backlight_set(level);
        return;
    }
    fade_abort();
    level = clamp_level(level);
    uint32_t duty = (uint32_t)level * BL_DUTY_MAX / BL_LEVEL_MAX;
    /* NO_WAIT：fade 由 LEDC 硬件走完，调用方不阻塞。唤醒路径在 button/powersave
     * 任务里，不能为一个背光动画卡 100 多毫秒。*/
    ledc_set_fade_with_time(BL_LEDC_MODE, BL_LEDC_CHANNEL, duty, ramp_ms);
    ledc_fade_start(BL_LEDC_MODE, BL_LEDC_CHANNEL, LEDC_FADE_NO_WAIT);
}

void bsp_backlight_off(void)
{
    if (!s_ready) return;
    fade_abort();
    ledc_set_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL, 0);
    ledc_update_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL);
}

esp_err_t bsp_backlight_init(void)
{
    if (s_ready) return ESP_OK;

    ledc_timer_config_t timer = {
        .speed_mode = BL_LEDC_MODE,
        .timer_num = BL_LEDC_TIMER,
        .duty_resolution = BL_LEDC_RES,
        .freq_hz = BL_LEDC_FREQ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "ledc timer config failed");

    ledc_channel_config_t channel = {
        .gpio_num = BL_PIN,
        .speed_mode = BL_LEDC_MODE,
        .channel = BL_LEDC_CHANNEL,
        .timer_sel = BL_LEDC_TIMER,
        .intr_type = LEDC_INTR_DISABLE,
        .duty = (uint32_t)BL_LEVEL_DEFAULT * BL_DUTY_MAX / BL_LEVEL_MAX,
        .hpoint = 0,
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), TAG, "ledc channel config failed");
    /* light-sleep 期间保持 LEDC 输出（CONFIG_PM_SLP_DISABLE_GPIO 默认会把引脚浮空，
     * 背光驱动输入悬空可能微亮/闪烁）。息屏时占空比为 0，保持即为常灭。*/
    gpio_sleep_sel_dis(BL_PIN);

    /* 装 fade 服务供 bsp_backlight_ramp 用；失败不致命，ramp 自动退化为瞬时。*/
    s_fade_ready = (ledc_fade_func_install(0) == ESP_OK);
    if (!s_fade_ready) ESP_LOGW(TAG, "ledc fade install failed, ramp degraded to instant");

    s_ready = true;
    ESP_LOGI(TAG, "backlight PWM ready on IO%d (%dHz), default %d%%",
             BL_PIN, BL_LEDC_FREQ, BL_LEVEL_DEFAULT);
    return ESP_OK;
}
