#include "bsp_backlight.h"

#include <stdbool.h>
#include <stdint.h>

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

static int clamp_level(int level)
{
    if (level < BL_LEVEL_MIN) level = BL_LEVEL_MIN;
    if (level > BL_LEVEL_MAX) level = BL_LEVEL_MAX;
    return level;
}

void bsp_backlight_set(int level)
{
    if (!s_ready) return;
    level = clamp_level(level);
    uint32_t duty = (uint32_t)level * BL_DUTY_MAX / BL_LEVEL_MAX;
    ledc_set_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL, duty);
    ledc_update_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL);
}

void bsp_backlight_off(void)
{
    if (!s_ready) return;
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

    s_ready = true;
    ESP_LOGI(TAG, "backlight PWM ready on IO%d (%dHz), default %d%%",
             BL_PIN, BL_LEDC_FREQ, BL_LEVEL_DEFAULT);
    return ESP_OK;
}
