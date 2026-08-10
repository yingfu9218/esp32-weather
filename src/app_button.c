#include "app_button.h"

#include <stdbool.h>
#include <stdint.h>

#include "app_brightness.h"
#include "app_powersave.h"
#include "app_xiaozhi.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_sleep.h"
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
/* 息屏时降到 8Hz：50Hz 轮询让 auto light-sleep 每 20ms 醒一次，每次唤醒还要付
 * flash-ready 等待(sdkconfig 配了 2ms)+PLL 重锁的固定开销，是息屏耗电大头之一。
 * 按键响应不受影响：IO38 配了 GPIO light-sleep 唤醒（见 app_button_init），按下
 * 瞬间芯片就醒，最多再等一个轮询周期被采样到。*/
#define BUTTON_POLL_SLEEP_MS 120
#define BUTTON_DEBOUNCE_MS 40
#define GPIO1_PROBE_LOG_MS 1000
#define BUTTON_TASK_STACK 3072
#define BUTTON_TASK_PRIORITY 2

static const char *TAG = "app_button";
static bool s_initialized;
static TaskHandle_t s_task;

/* IO38 按下（低电平）中断：立即叫醒 button_task 采样。息屏轮询是 120ms 一次，
 * 而轻点一下通常只有 80-150ms，纯轮询会整个漏掉（表现为"按一下不亮、按两下才亮"）；
 * GPIO 唤醒只把芯片从 light-sleep 拽醒、并不会打断任务的 vTaskDelay，所以必须用
 * 中断通知任务本身。用电平触发是因为 light-sleep GPIO 唤醒只支持电平型、与中断
 * 共用同一 int_type；电平触发按住期间会风暴，故 ISR 先关自己的中断，任务确认
 * 松开（高电平）后再重新武装。*/
static void IRAM_ATTR button_press_isr(void *arg)
{
    (void)arg;
    gpio_intr_disable(BUTTON_PIN);
    BaseType_t hpw = pdFALSE;
    if (s_task) vTaskNotifyGiveFromISR(s_task, &hpw);
    portYIELD_FROM_ISR(hpw);
}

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
        /* 慢采样只用于"息屏且两个键都完全静止"的稳态。任一键处于按下态或去抖
         * 进行中（last != stable）都立即回到 20ms：去抖要按实际间隔累计，120ms
         * 步进会把确认拖到几百毫秒。等待用 notify 而非 vTaskDelay——IO38 按下
         * 中断能瞬间打断 120ms 的睡眠等待，轻点不再落在采样间隙里。IO1 不能加
         * 中断（其三态采样自己要翻上下拉，静态中断配置必被误触发），但它语义是
         * 长按说话，120ms 首采足够，采到后同样进入快节奏。*/
        bool mid_action = stable_pressed || mic_stable ||
                          last_sample != stable_pressed || mic_last != mic_stable;
        uint32_t poll_ms = (app_brightness_screen_is_on() || mid_action)
                               ? BUTTON_POLL_MS : BUTTON_POLL_SLEEP_MS;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(poll_ms));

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
            gpio1_probe_ms += poll_ms;
        }

        if (mic_sample_now != mic_last) { mic_last = mic_sample_now; mic_changed_ms = 0; }
        else if (mic_changed_ms < BUTTON_DEBOUNCE_MS) { mic_changed_ms += poll_ms; }
        else if (mic_sample_now != mic_stable) {
            mic_stable = mic_sample_now;
            ESP_LOGI(TAG, "mic button %s raw=%d pu=%d pd=%d state=%s idle=%s",
                     mic_stable ? "pressed" : "released",
                     mic_now.raw_level, mic_now.pullup_level, mic_now.pulldown_level,
                     mic_button_state_name(mic_now.state),
                     mic_button_state_name(s_mic_idle_state));
            if (mic_stable) {
                /* 息屏时先唤醒整机：节能态小智 ws 已断开，直接录音只会静默失败。
                 * 亮屏触发 exit_low_power（含 ws 重连），按住不放的录音意图由
                 * press_pending 机制在连上后自动兑现。*/
                if (!app_brightness_screen_is_on()) {
                    app_brightness_screen_on();
                    app_powersave_notify_activity();
                }
                lvgl_port_lock();
                lv_async_call(xiaozhi_press_async_cb, NULL);
                lvgl_port_unlock();
            } else {
                app_xiaozhi_release();
            }
        }

        bool sample = button_is_pressed();
        /* 松开（高电平）时重新武装按下中断；按住期间保持关闭免电平风暴。
         * 在高电平时 enable 不会立即触发，是安全的。*/
        if (!sample) gpio_intr_enable(BUTTON_PIN);
        if (sample != last_sample) {
            last_sample = sample;
            changed_ms = 0;
            continue;
        }

        if (changed_ms < BUTTON_DEBOUNCE_MS) {
            changed_ms += poll_ms;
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

    /* IO38 配 light-sleep GPIO 唤醒（低电平=按下）：息屏轮询降到 8Hz 后，按键
     * 响应不靠轮询频率——按下瞬间把芯片从 light-sleep 拽醒，下个循环即被采样。
     * 同时钉住睡眠期间的上拉，防 PM_SLP_DISABLE_GPIO 把引脚放飘产生误唤醒。*/
    gpio_sleep_set_direction(BUTTON_PIN, GPIO_MODE_INPUT);
    gpio_sleep_set_pull_mode(BUTTON_PIN, GPIO_PULLUP_ONLY);
    if (gpio_wakeup_enable(BUTTON_PIN, GPIO_INTR_LOW_LEVEL) == ESP_OK) {
        esp_err_t wake_err = esp_sleep_enable_gpio_wakeup();
        if (wake_err != ESP_OK) {
            ESP_LOGW(TAG, "gpio sleep wakeup enable failed: %s", esp_err_to_name(wake_err));
        }
    }

    /* IO38 按下中断（见 button_press_isr 注释）。gpio_wakeup_enable 已把 int_type
     * 设为低电平，这里只挂 handler 并使能。装不上只降级为纯轮询（轻点可能漏），
     * 不影响启动。*/
    esp_err_t isr_err = gpio_install_isr_service(0);
    if (isr_err == ESP_OK || isr_err == ESP_ERR_INVALID_STATE) {  /* INVALID_STATE=别处已装 */
        if (gpio_isr_handler_add(BUTTON_PIN, button_press_isr, NULL) == ESP_OK) {
            gpio_intr_enable(BUTTON_PIN);
        } else {
            ESP_LOGW(TAG, "IO38 isr handler add failed; 轻点唤醒退化为轮询");
        }
    } else {
        ESP_LOGW(TAG, "gpio isr service install failed: %s", esp_err_to_name(isr_err));
    }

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
                                 BUTTON_TASK_PRIORITY, &s_task);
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
