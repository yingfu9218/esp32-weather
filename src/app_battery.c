#include "app_battery.h"

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "ui_data.h"

/* IO8 = ADC1_CHANNEL_7（ESP32-S3）。R20/R22 = 100k/100k → 实测电压需 ×2。*/
#define BAT_ADC_UNIT       ADC_UNIT_1
#define BAT_ADC_CHANNEL    ADC_CHANNEL_7
#define BAT_ADC_ATTEN      ADC_ATTEN_DB_12   /* 量程 ~0-3.1V，覆盖 VBAT/2≤2.1V */
#define BAT_DIVIDER_NUM    2                 /* (R20+R22)/R22 = 2 */

#define BAT_PIN_CHG        45                /* CHG#  低=充电中 */
#define BAT_PIN_PGOOD      46                /* PGOOD# 低=外部电源就绪 */

#define BAT_SAMPLES        16
#define BAT_POLL_MS        10000
#define BAT_TASK_STACK     3072
#define BAT_TASK_PRIORITY  1

static const char *TAG = "app_battery";
static bool s_initialized;
static SemaphoreHandle_t s_lock;
static int s_percent;
static int s_charging;
static bool s_external = true;  /* 默认按外部供电处理，避免未采样时误息屏 */

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static bool s_cali_ok;

/* 锂电池单体 开路电压(mV) -> 电量(%) 查表，线性插值。*/
typedef struct { int mv; int pct; } bat_point_t;
static const bat_point_t BAT_LUT[] = {
    {4200, 100}, {4100, 95}, {4000, 85}, {3950, 80}, {3900, 75},
    {3850, 65},  {3800, 55}, {3750, 45}, {3700, 35}, {3650, 25},
    {3600, 15},  {3550, 10}, {3500, 7},  {3400, 3},  {3300, 0},
};
#define BAT_LUT_N ((int)(sizeof(BAT_LUT) / sizeof(BAT_LUT[0])))

static int bat_mv_to_pct(int mv)
{
    if (mv >= BAT_LUT[0].mv) return 100;
    if (mv <= BAT_LUT[BAT_LUT_N - 1].mv) return 0;
    for (int i = 0; i < BAT_LUT_N - 1; i++) {
        int hi = BAT_LUT[i].mv, lo = BAT_LUT[i + 1].mv;
        if (mv <= hi && mv >= lo) {
            int phi = BAT_LUT[i].pct, plo = BAT_LUT[i + 1].pct;
            return plo + (mv - lo) * (phi - plo) / (hi - lo);
        }
    }
    return 0;
}

static esp_err_t bat_adc_init(void)
{
    adc_oneshot_unit_init_cfg_t unit_cfg = {.unit_id = BAT_ADC_UNIT};
    ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&unit_cfg, &s_adc), TAG, "adc unit init failed");

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = BAT_ADC_ATTEN,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_RETURN_ON_ERROR(adc_oneshot_config_channel(s_adc, BAT_ADC_CHANNEL, &chan_cfg),
                        TAG, "adc channel config failed");

    adc_cali_curve_fitting_config_t cali_cfg = {
        .unit_id = BAT_ADC_UNIT,
        .chan = BAT_ADC_CHANNEL,
        .atten = BAT_ADC_ATTEN,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_cali_create_scheme_curve_fitting(&cali_cfg, &s_cali) == ESP_OK) {
        s_cali_ok = true;
    } else {
        ESP_LOGW(TAG, "ADC calibration unavailable, using raw ratio");
    }
    return ESP_OK;
}

static esp_err_t bat_gpio_init(void)
{
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << BAT_PIN_CHG) | (1ULL << BAT_PIN_PGOOD),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,   /* 开漏信号靠内部上拉，勿外接 3V3（strapping）*/
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&cfg);
}

/* 读取一次 VBAT(mV)。*/
static esp_err_t bat_read_mv(int *vbat_mv)
{
    int raw_sum = 0;
    for (int i = 0; i < BAT_SAMPLES; i++) {
        int raw = 0;
        ESP_RETURN_ON_ERROR(adc_oneshot_read(s_adc, BAT_ADC_CHANNEL, &raw),
                            TAG, "adc read failed");
        raw_sum += raw;
    }
    int raw_avg = raw_sum / BAT_SAMPLES;

    int mv = 0;
    if (s_cali_ok) {
        ESP_RETURN_ON_ERROR(adc_cali_raw_to_voltage(s_cali, raw_avg, &mv),
                            TAG, "adc cali convert failed");
    } else {
        /* 兜底：12 位 + 12dB 约 0-3100mV 线性近似。*/
        mv = raw_avg * 3100 / 4095;
    }
    *vbat_mv = mv * BAT_DIVIDER_NUM;
    return ESP_OK;
}

static void battery_async_cb(void *user_data)
{
    (void)user_data;
    int percent, charging;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    percent = s_percent;
    charging = s_charging;
    xSemaphoreGive(s_lock);
    ui_battery_update(percent, charging);
}

static void push_battery_update(int percent, int charging, bool external)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_percent = percent;
    s_charging = charging;
    s_external = external;
    xSemaphoreGive(s_lock);

    lvgl_port_lock();
    lv_async_call(battery_async_cb, NULL);
    lvgl_port_unlock();
}

static void battery_task(void *arg)
{
    (void)arg;
    while (1) {
        int vbat_mv = 0;
        esp_err_t err = bat_read_mv(&vbat_mv);
        if (err == ESP_OK) {
            int percent = bat_mv_to_pct(vbat_mv);
            /* 两根开漏信号均为低有效：USB 就绪且正在充电时才算“充电中”。*/
            int pgood = gpio_get_level(BAT_PIN_PGOOD);
            int chg = gpio_get_level(BAT_PIN_CHG);
            int charging = (pgood == 0 && chg == 0) ? 1 : 0;
            bool external = (pgood == 0);  /* PGOOD# 低=外部(USB)供电就绪 */
            ESP_LOGI(TAG, "VBAT=%dmV pct=%d%% chg=%d (pgood=%d chg#=%d)",
                     vbat_mv, percent, charging, pgood, chg);
            push_battery_update(percent, charging, external);
        } else {
            ESP_LOGW(TAG, "battery read failed: %s", esp_err_to_name(err));
        }
        vTaskDelay(pdMS_TO_TICKS(BAT_POLL_MS));
    }
}

bool app_battery_on_external_power(void)
{
    bool external = true;
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        external = s_external;
        xSemaphoreGive(s_lock);
    }
    return external;
}

esp_err_t app_battery_init(void)
{
    if (s_initialized) return ESP_OK;

    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock != NULL, ESP_ERR_NO_MEM, TAG, "battery lock create failed");
    ESP_RETURN_ON_ERROR(bat_adc_init(), TAG, "battery adc init failed");
    ESP_RETURN_ON_ERROR(bat_gpio_init(), TAG, "battery gpio init failed");

    BaseType_t ret = xTaskCreate(battery_task, "battery", BAT_TASK_STACK, NULL,
                                 BAT_TASK_PRIORITY, NULL);
    ESP_RETURN_ON_FALSE(ret == pdPASS, ESP_ERR_NO_MEM, TAG, "battery task create failed");
    s_initialized = true;
    return ESP_OK;
}
