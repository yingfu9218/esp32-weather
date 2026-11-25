#include "esp_err.h"
#include "esp_log.h"
#include "esp_system.h"
#include "app_aht20.h"
#include "app_battery.h"
#include "app_brightness.h"
#include "app_button.h"
#include "app_powersave.h"
#include "app_wifi.h"
#include "app_httpd.h"
#include "app_lightbox.h"
#include "app_time.h"
#include "app_volume.h"
#include "app_weather.h"
#include "app_claude.h"
#include "app_antigravity.h"
#include "app_codex.h"
#include "app_host_monitor.h"
#include "bsp_audio.h"
#include "app_opus.h"
#include "app_xiaozhi.h"
#include "app_xiaozhi_wake.h"
#include "lvgl_port.h"

static const char *TAG = "app";

/* 开机第一件事：把上次是怎么没的打出来。
 *
 * 设备"偶尔自己重启"有四类完全不同的成因，靠现象根本分不开，但复位原因寄存器
 * 一句话就能定位：BROWNOUT=供电跌落（电池内阻大、唤醒瞬间背光+WiFi+功放同时拉
 * 电流），TASK_WDT=某任务饿死看门狗（上一次日志里有任务名），PANIC=崩溃或
 * abort（含 LVGL 断言，上一次日志里有 backtrace），SW=代码主动重启。
 * 没有这一行，排查只能靠猜。*/
static void log_reset_reason(void)
{
    esp_reset_reason_t r = esp_reset_reason();
    const char *name;
    switch (r) {
        case ESP_RST_POWERON:   name = "上电/复位键"; break;
        case ESP_RST_EXT:       name = "外部复位引脚"; break;
        case ESP_RST_SW:        name = "软件 esp_restart()"; break;
        case ESP_RST_PANIC:     name = "崩溃或 abort — 看上一次日志的 backtrace"; break;
        case ESP_RST_INT_WDT:   name = "中断看门狗 — 有代码长时间关中断"; break;
        case ESP_RST_TASK_WDT:  name = "任务看门狗 — 看上一次日志里超时的任务名"; break;
        case ESP_RST_WDT:       name = "其它看门狗"; break;
        case ESP_RST_BROWNOUT:  name = "欠压 brownout — 供电在瞬时大电流下跌落"; break;
        case ESP_RST_DEEPSLEEP: name = "深睡唤醒"; break;
        default:                name = "未知"; break;
    }
    ESP_LOGW(TAG, "=== reset reason = %d (%s) ===", (int)r, name);
}

void app_main(void)
{
    log_reset_reason();
    ESP_ERROR_CHECK(lvgl_port_init());
    esp_err_t brightness_ret = app_brightness_init();
    if (brightness_ret != ESP_OK) {
        ESP_LOGE(TAG, "brightness init failed: %s", esp_err_to_name(brightness_ret));
    }
    /* 节能服务尽早初始化：仅依赖背光服务，需趁内部 RAM 充足时创建任务，
     * 否则放到 app_main 末尾会因小智/唤醒模型占满内部堆而 NO_MEM 失败。*/
    esp_err_t powersave_ret = app_powersave_init();
    if (powersave_ret != ESP_OK) {
        ESP_LOGE(TAG, "powersave init failed: %s", esp_err_to_name(powersave_ret));
    }
    esp_err_t wifi_ret = app_wifi_init();
    if (wifi_ret != ESP_OK) {
        ESP_LOGE(TAG, "WiFi init failed: %s", esp_err_to_name(wifi_ret));
    }
    esp_err_t lightbox_ret = app_lightbox_init();
    if (lightbox_ret != ESP_OK) {
        ESP_LOGE(TAG, "LightBox init failed: %s", esp_err_to_name(lightbox_ret));
    }
    esp_err_t audio_ret = bsp_audio_init();
    if (audio_ret != ESP_OK) {
        ESP_LOGE(TAG, "audio init failed: %s", esp_err_to_name(audio_ret));
    }
    esp_err_t volume_ret = app_volume_init();
    if (volume_ret != ESP_OK) {
        ESP_LOGE(TAG, "volume init failed: %s", esp_err_to_name(volume_ret));
    }
    esp_err_t opus_ret = app_opus_init();
    if (opus_ret != ESP_OK) {
        ESP_LOGE(TAG, "opus init failed: %s", esp_err_to_name(opus_ret));
    }
    esp_err_t xiaozhi_ret = app_xiaozhi_init();
    if (xiaozhi_ret != ESP_OK) {
        ESP_LOGE(TAG, "xiaozhi init failed: %s", esp_err_to_name(xiaozhi_ret));
    }
    esp_err_t button_ret = app_button_init();
    if (button_ret != ESP_OK) {
        ESP_LOGE(TAG, "button init failed: %s", esp_err_to_name(button_ret));
    }
    esp_err_t aht20_ret = app_aht20_init();
    if (aht20_ret != ESP_OK) {
        ESP_LOGE(TAG, "AHT20 init failed: %s", esp_err_to_name(aht20_ret));
    }
    esp_err_t battery_ret = app_battery_init();
    if (battery_ret != ESP_OK) {
        ESP_LOGE(TAG, "battery init failed: %s", esp_err_to_name(battery_ret));
    }
    esp_err_t httpd_ret = app_httpd_start();
    if (httpd_ret != ESP_OK) {
        ESP_LOGE(TAG, "httpd start failed: %s", esp_err_to_name(httpd_ret));
    }
    esp_err_t time_ret = app_time_init();
    if (time_ret != ESP_OK) {
        ESP_LOGE(TAG, "time init failed: %s", esp_err_to_name(time_ret));
    }
    esp_err_t weather_ret = app_weather_init();
    if (weather_ret != ESP_OK) {
        ESP_LOGE(TAG, "weather init failed: %s", esp_err_to_name(weather_ret));
    }
    esp_err_t claude_ret = app_claude_init();
    if (claude_ret != ESP_OK) {
        ESP_LOGE(TAG, "claude init failed: %s", esp_err_to_name(claude_ret));
    }
    esp_err_t antigravity_ret = app_antigravity_init();
    if (antigravity_ret != ESP_OK) {
        ESP_LOGE(TAG, "antigravity init failed: %s", esp_err_to_name(antigravity_ret));
    }
    esp_err_t codex_ret = app_codex_init();
    if (codex_ret != ESP_OK) {
        ESP_LOGE(TAG, "codex init failed: %s", esp_err_to_name(codex_ret));
    }
    esp_err_t host_monitor_ret = app_host_monitor_init();
    if (host_monitor_ret != ESP_OK) {
        ESP_LOGE(TAG, "host monitor init failed: %s", esp_err_to_name(host_monitor_ret));
    }
    esp_err_t wake_ret = app_xiaozhi_wake_init();
    if (wake_ret != ESP_OK) {
        ESP_LOGE(TAG, "xiaozhi wake init failed: %s", esp_err_to_name(wake_ret));
    }
    ESP_LOGI(TAG, "LVGL weather UI started");
}
