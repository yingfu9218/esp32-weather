#include "esp_err.h"
#include "esp_log.h"
#include "app_aht20.h"
#include "app_wifi.h"
#include "app_httpd.h"
#include "app_time.h"
#include "app_weather.h"
#include "app_claude.h"
#include "lvgl_port.h"

static const char *TAG = "app";

void app_main(void)
{
    ESP_ERROR_CHECK(lvgl_port_init());
    esp_err_t wifi_ret = app_wifi_init();
    if (wifi_ret != ESP_OK) {
        ESP_LOGE(TAG, "WiFi init failed: %s", esp_err_to_name(wifi_ret));
    }
    esp_err_t aht20_ret = app_aht20_init();
    if (aht20_ret != ESP_OK) {
        ESP_LOGE(TAG, "AHT20 init failed: %s", esp_err_to_name(aht20_ret));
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
    ESP_LOGI(TAG, "LVGL weather UI started");
}
