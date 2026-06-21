#include "app_aht20.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "ui_data.h"

#define AHT20_I2C_PORT I2C_NUM_1
#define AHT20_I2C_ADDR 0x38
#define AHT20_PIN_SDA 4
#define AHT20_PIN_SCL 5
#define AHT20_I2C_HZ 100000
#define AHT20_TIMEOUT_MS 100
#define AHT20_POLL_MS 5000
#define AHT20_TASK_STACK 3072
#define AHT20_TASK_PRIORITY 1

static const char *TAG = "app_aht20";
static bool s_initialized;
static SemaphoreHandle_t s_lock;
static volatile bool s_paused;   /* 节能息屏：跳过温湿度采样 */
static int s_temperature;
static int s_humidity;

static esp_err_t aht20_write_cmd(const uint8_t *cmd, size_t len)
{
    return i2c_master_write_to_device(AHT20_I2C_PORT, AHT20_I2C_ADDR,
                                      cmd, len, pdMS_TO_TICKS(AHT20_TIMEOUT_MS));
}

static esp_err_t aht20_read(uint8_t *data, size_t len)
{
    return i2c_master_read_from_device(AHT20_I2C_PORT, AHT20_I2C_ADDR,
                                       data, len, pdMS_TO_TICKS(AHT20_TIMEOUT_MS));
}

static esp_err_t aht20_hw_init(void)
{
    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = AHT20_PIN_SDA,
        .scl_io_num = AHT20_PIN_SCL,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = AHT20_I2C_HZ,
        .clk_flags = 0,
    };
    ESP_RETURN_ON_ERROR(i2c_param_config(AHT20_I2C_PORT, &conf),
                        TAG, "AHT20 i2c_param_config failed");
    ESP_RETURN_ON_ERROR(i2c_driver_install(AHT20_I2C_PORT, conf.mode, 0, 0, 0),
                        TAG, "AHT20 i2c_driver_install failed");

    vTaskDelay(pdMS_TO_TICKS(40));
    uint8_t status = 0;
    esp_err_t err = aht20_read(&status, sizeof(status));
    if (err != ESP_OK) return err;

    if ((status & 0x08) == 0) {
        const uint8_t init_cmd[] = {0xBE, 0x08, 0x00};
        ESP_RETURN_ON_ERROR(aht20_write_cmd(init_cmd, sizeof(init_cmd)),
                            TAG, "AHT20 init command failed");
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_LOGI(TAG, "AHT20 ready: addr=0x%02x status=0x%02x", AHT20_I2C_ADDR, status);
    return ESP_OK;
}

static esp_err_t aht20_read_values(int *temperature, int *humidity)
{
    const uint8_t measure_cmd[] = {0xAC, 0x33, 0x00};
    uint8_t data[6] = {0};
    ESP_RETURN_ON_ERROR(aht20_write_cmd(measure_cmd, sizeof(measure_cmd)),
                        TAG, "AHT20 measure command failed");
    vTaskDelay(pdMS_TO_TICKS(80));
    ESP_RETURN_ON_ERROR(aht20_read(data, sizeof(data)), TAG, "AHT20 read failed");

    if (data[0] & 0x80) return ESP_ERR_INVALID_STATE;
    uint32_t raw_h = ((uint32_t)data[1] << 12) | ((uint32_t)data[2] << 4) | (data[3] >> 4);
    uint32_t raw_t = (((uint32_t)data[3] & 0x0F) << 16) | ((uint32_t)data[4] << 8) | data[5];
    float hum = ((float)raw_h * 100.0f) / 1048576.0f;
    float temp = (((float)raw_t * 200.0f) / 1048576.0f) - 50.0f;

    int h = (int)(hum + 0.5f);
    if (h < 0) h = 0;
    if (h > 100) h = 100;
    *humidity = h;
    *temperature = (int)(temp >= 0.0f ? temp + 0.5f : temp - 0.5f);
    return ESP_OK;
}

static void clock_sensor_async_cb(void *user_data)
{
    (void)user_data;
    int temperature;
    int humidity;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    temperature = s_temperature;
    humidity = s_humidity;
    xSemaphoreGive(s_lock);

    ui_clock_sensor_update(temperature, humidity);
}

static void push_clock_sensor_update(int temperature, int humidity)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_temperature = temperature;
    s_humidity = humidity;
    xSemaphoreGive(s_lock);

    lvgl_port_lock();
    lv_async_call(clock_sensor_async_cb, NULL);
    lvgl_port_unlock();
}

void app_aht20_set_paused(bool paused)
{
    s_paused = paused;
}

static void aht20_task(void *arg)
{
    (void)arg;
    while (1) {
        if (s_paused) {
            vTaskDelay(pdMS_TO_TICKS(AHT20_POLL_MS));
            continue;
        }
        int temperature = 0;
        int humidity = 0;
        esp_err_t err = aht20_read_values(&temperature, &humidity);
        if (err == ESP_OK) {
            push_clock_sensor_update(temperature, humidity);
        } else {
            ESP_LOGW(TAG, "AHT20 read values failed: %s", esp_err_to_name(err));
        }
        vTaskDelay(pdMS_TO_TICKS(AHT20_POLL_MS));
    }
}

esp_err_t app_aht20_init(void)
{
    if (s_initialized) return ESP_OK;

    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock != NULL, ESP_ERR_NO_MEM, TAG, "AHT20 lock create failed");
    ESP_RETURN_ON_ERROR(aht20_hw_init(), TAG, "AHT20 init failed");

    BaseType_t ret = xTaskCreate(aht20_task, "aht20", AHT20_TASK_STACK, NULL,
                                 AHT20_TASK_PRIORITY, NULL);
    ESP_RETURN_ON_FALSE(ret == pdPASS, ESP_ERR_NO_MEM, TAG, "AHT20 task create failed");
    s_initialized = true;
    return ESP_OK;
}
