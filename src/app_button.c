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
#include "lvgl_port.h"
#include "ui.h"

#define BUTTON_PIN 38
#define BUTTON_ACTIVE_LEVEL 0
#define MIC_BUTTON_PIN 1
#define BUTTON_POLL_MS 20
#define BUTTON_DEBOUNCE_MS 40
#define BUTTON_TASK_STACK 2048
#define BUTTON_TASK_PRIORITY 2

static const char *TAG = "app_button";
static bool s_initialized;
static int s_mic_idle_level = 1;

static bool button_is_pressed(void)
{
    return gpio_get_level(BUTTON_PIN) == BUTTON_ACTIVE_LEVEL;
}

static bool mic_button_is_pressed(void)
{
    return gpio_get_level(MIC_BUTTON_PIN) != s_mic_idle_level;
}

static void nav_to_xiaozhi_from_button(void)
{
    /* 按钮任务不在 LVGL 事件回调中，可直接用同步版本。
     * 同步 nav 会立即 lazy-create page 12 并加载，确保
     * 后续 app_xiaozhi_press() 调 ui_xiaozhi_set_state() 时
     * s_ripple[]/s_mic_img 已有效，动画才能正常启动。 */
    lvgl_port_lock();
    ui_nav_to(12);
    lvgl_port_unlock();
}

static void button_task(void *arg)
{
    (void)arg;

    bool stable_pressed = button_is_pressed();
    bool last_sample = stable_pressed;
    uint32_t changed_ms = 0;
    bool mic_stable = mic_button_is_pressed();
    bool mic_last = mic_stable;
    uint32_t mic_changed_ms = 0;

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));

        /* IO1 麦克风按键：按下→开始说话(并跳转第12页)，松开→结束 */
        bool mic_sample = mic_button_is_pressed();
        if (mic_sample != mic_last) { mic_last = mic_sample; mic_changed_ms = 0; }
        else if (mic_changed_ms < BUTTON_DEBOUNCE_MS) { mic_changed_ms += BUTTON_POLL_MS; }
        else if (mic_sample != mic_stable) {
            mic_stable = mic_sample;
            ESP_LOGI(TAG, "mic button %s", mic_stable ? "pressed" : "released");
            if (mic_stable) {
                nav_to_xiaozhi_from_button();
                app_xiaozhi_press();
            } else {
                app_xiaozhi_release();
            }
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
    vTaskDelay(pdMS_TO_TICKS(BUTTON_DEBOUNCE_MS));
    s_mic_idle_level = gpio_get_level(MIC_BUTTON_PIN);

    BaseType_t ret = xTaskCreate(button_task, "button", BUTTON_TASK_STACK, NULL,
                                 BUTTON_TASK_PRIORITY, NULL);
    ESP_RETURN_ON_FALSE(ret == pdPASS, ESP_ERR_NO_MEM, TAG, "button task create failed");

    s_initialized = true;
    ESP_LOGI(TAG, "screen button ready on IO%d, mic button on IO%d idle_level=%d",
             BUTTON_PIN, MIC_BUTTON_PIN, s_mic_idle_level);
    return ESP_OK;
}
