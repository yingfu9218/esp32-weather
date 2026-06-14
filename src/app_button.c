#include "app_button.h"

#include <stdbool.h>
#include <stdint.h>

#include "app_brightness.h"
#include "app_xiaozhi.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ui.h"

#define BUTTON_PIN 38
#define BUTTON_ACTIVE_LEVEL 0
#define MIC_BUTTON_PIN 1
#define MIC_BUTTON_ACTIVE_LEVEL 0
#define BUTTON_POLL_MS 20
#define BUTTON_DEBOUNCE_MS 40
#define BUTTON_TASK_STACK 2048
#define BUTTON_TASK_PRIORITY 2

static const char *TAG = "app_button";
static bool s_initialized;

static bool button_is_pressed(void)
{
    return gpio_get_level(BUTTON_PIN) == BUTTON_ACTIVE_LEVEL;
}

static void button_task(void *arg)
{
    (void)arg;

    bool stable_pressed = button_is_pressed();
    bool last_sample = stable_pressed;
    uint32_t changed_ms = 0;

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));

        /* IO1 麦克风按键：按下→开始说话(并跳转第12页)，松开→结束 */
        static bool mic_last, mic_stable;
        static uint32_t mic_changed;
        bool mic_sample = gpio_get_level(MIC_BUTTON_PIN) == MIC_BUTTON_ACTIVE_LEVEL;
        if (mic_sample != mic_last) { mic_last = mic_sample; mic_changed = 0; }
        else if (mic_changed < BUTTON_DEBOUNCE_MS) { mic_changed += BUTTON_POLL_MS; }
        else if (mic_sample != mic_stable) {
            mic_stable = mic_sample;
            if (mic_stable) { ui_nav_to_async(12); app_xiaozhi_press(); }
            else { app_xiaozhi_release(); }
        }

        bool sample = button_is_pressed();
        if (sample != last_sample) {
            last_sample = sample;
            changed_ms = 0;
            continue;
        }

        if (changed_ms < BUTTON_DEBOUNCE_MS) {
            changed_ms += BUTTON_POLL_MS;
            continue;
        }

        if (sample == stable_pressed) continue;

        stable_pressed = sample;
        if (!stable_pressed) {
            app_brightness_toggle_screen();
        }
    }
}

esp_err_t app_button_init(void)
{
    if (s_initialized) return ESP_OK;

    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << BUTTON_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "button gpio config failed");

    gpio_config_t mic_cfg = {
        .pin_bit_mask = 1ULL << MIC_BUTTON_PIN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&mic_cfg), TAG, "mic button gpio config failed");

    BaseType_t ret = xTaskCreate(button_task, "button", BUTTON_TASK_STACK, NULL,
                                 BUTTON_TASK_PRIORITY, NULL);
    ESP_RETURN_ON_FALSE(ret == pdPASS, ESP_ERR_NO_MEM, TAG, "button task create failed");

    s_initialized = true;
    ESP_LOGI(TAG, "screen button ready on IO%d", BUTTON_PIN);
    return ESP_OK;
}
