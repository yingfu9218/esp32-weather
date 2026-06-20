#include "app_button.h"

#include <stdbool.h>
#include <stdint.h>

#include "app_brightness.h"
#include "app_powersave.h"
#include "app_xiaozhi.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl_port.h"
#include "ui.h"

#define BUTTON_PIN 38
#define BUTTON_ACTIVE_LEVEL 0
#define MIC_BUTTON_PIN 1
#define BUTTON_POLL_MS 20
#define BUTTON_DEBOUNCE_MS 40
#define GPIO1_PROBE_LOG_MS 1000
#define BUTTON_TASK_STACK 3072
#define BUTTON_TASK_PRIORITY 2

static const char *TAG = "app_button";
static bool s_initialized;

typedef enum {
    MIC_BUTTON_OPEN = 0,
    MIC_BUTTON_HELD_LOW,
    MIC_BUTTON_HELD_HIGH,
} mic_button_state_t;

typedef struct {
    mic_button_state_t state;
    int raw_level;
    int pullup_level;
    int pulldown_level;
} mic_button_sample_t;

static mic_button_state_t s_mic_idle_state = MIC_BUTTON_OPEN;

static bool button_is_pressed(void)
{
    return gpio_get_level(BUTTON_PIN) == BUTTON_ACTIVE_LEVEL;
}

static mic_button_sample_t mic_button_sample(void)
{
    mic_button_sample_t sample = {0};

    gpio_set_pull_mode(MIC_BUTTON_PIN, GPIO_FLOATING);
    esp_rom_delay_us(50);
    sample.raw_level = gpio_get_level(MIC_BUTTON_PIN);

    gpio_set_pull_mode(MIC_BUTTON_PIN, GPIO_PULLUP_ONLY);
    esp_rom_delay_us(50);
    sample.pullup_level = gpio_get_level(MIC_BUTTON_PIN);

    gpio_set_pull_mode(MIC_BUTTON_PIN, GPIO_PULLDOWN_ONLY);
    esp_rom_delay_us(50);
    sample.pulldown_level = gpio_get_level(MIC_BUTTON_PIN);

    if (sample.pullup_level == 0 && sample.pulldown_level == 0) {
        sample.state = MIC_BUTTON_HELD_LOW;
    } else if (sample.pullup_level == 1 && sample.pulldown_level == 1) {
        sample.state = MIC_BUTTON_HELD_HIGH;
    } else {
        sample.state = MIC_BUTTON_OPEN;
    }
    return sample;
}

static bool mic_button_is_pressed(mic_button_state_t state)
{
    return state != s_mic_idle_state;
}

static const char *mic_button_state_name(mic_button_state_t state)
{
    switch (state) {
        case MIC_BUTTON_HELD_LOW: return "held-low";
        case MIC_BUTTON_HELD_HIGH: return "held-high";
        default: return "open";
    }
}

static void xiaozhi_press_async_cb(void *user_data)
{
    (void)user_data;
    ui_nav_to(12);
    app_xiaozhi_press();
}

static void button_task(void *arg)
{
    (void)arg;

    bool stable_pressed = button_is_pressed();
    bool last_sample = stable_pressed;
    uint32_t changed_ms = 0;
    mic_button_sample_t mic_initial = mic_button_sample();
    bool mic_stable = mic_button_is_pressed(mic_initial.state);
    bool mic_last = mic_stable;
    uint32_t mic_changed_ms = 0;
    uint32_t gpio1_probe_ms = GPIO1_PROBE_LOG_MS;

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));

        /* IO1 麦克风按键：按下→开始说话(并跳转第12页)，松开→结束 */
        mic_button_sample_t mic_now = mic_button_sample();
        bool mic_sample_now = mic_button_is_pressed(mic_now.state);
        if (gpio1_probe_ms >= GPIO1_PROBE_LOG_MS) {
            gpio1_probe_ms = 0;
            ESP_LOGI(TAG, "GPIO1 probe raw=%d pu=%d pd=%d state=%s idle=%s pressed=%d",
                     mic_now.raw_level, mic_now.pullup_level, mic_now.pulldown_level,
                     mic_button_state_name(mic_now.state),
                     mic_button_state_name(s_mic_idle_state),
                     mic_sample_now ? 1 : 0);
        } else {
            gpio1_probe_ms += BUTTON_POLL_MS;
        }

        if (mic_sample_now != mic_last) { mic_last = mic_sample_now; mic_changed_ms = 0; }
        else if (mic_changed_ms < BUTTON_DEBOUNCE_MS) { mic_changed_ms += BUTTON_POLL_MS; }
        else if (mic_sample_now != mic_stable) {
            mic_stable = mic_sample_now;
            ESP_LOGI(TAG, "mic button %s raw=%d pu=%d pd=%d state=%s idle=%s",
                     mic_stable ? "pressed" : "released",
                     mic_now.raw_level, mic_now.pullup_level, mic_now.pulldown_level,
                     mic_button_state_name(mic_now.state),
                     mic_button_state_name(s_mic_idle_state));
            if (mic_stable) {
                lvgl_port_lock();
                lv_async_call(xiaozhi_press_async_cb, NULL);
                lvgl_port_unlock();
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
            /* IO38 唤醒/息屏均视为一次活动，重置节能无操作计时。*/
            app_powersave_notify_activity();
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
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&mic_cfg), TAG, "mic button gpio config failed");
    mic_button_sample_t initial_mic_sample = mic_button_sample();
    s_mic_idle_state = initial_mic_sample.state;

    BaseType_t ret = xTaskCreate(button_task, "button", BUTTON_TASK_STACK, NULL,
                                 BUTTON_TASK_PRIORITY, NULL);
    ESP_RETURN_ON_FALSE(ret == pdPASS, ESP_ERR_NO_MEM, TAG, "button task create failed");

    s_initialized = true;
    ESP_LOGI(TAG, "screen button ready on IO%d, mic button on IO%d raw=%d pu=%d pd=%d idle=%s",
             BUTTON_PIN, MIC_BUTTON_PIN,
             initial_mic_sample.raw_level,
             initial_mic_sample.pullup_level,
             initial_mic_sample.pulldown_level,
             mic_button_state_name(s_mic_idle_state));
    return ESP_OK;
}
