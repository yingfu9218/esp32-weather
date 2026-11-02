#include "bsp_touch.h"

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TOUCH_I2C_PORT I2C_NUM_0
#define TOUCH_I2C_ADDR 0x38
#define TOUCH_PIN_SDA 39
#define TOUCH_PIN_SCL 40
#define TOUCH_PIN_INT 41
#define TOUCH_PIN_RST 42
#define TOUCH_I2C_HZ 400000
#define TOUCH_TIMEOUT_MS 100

#define TOUCH_RAW_W 320
#define TOUCH_RAW_H 480
#define TOUCH_OUT_W 480
#define TOUCH_OUT_H 320

#define TOUCH_SWAP_XY true
#define TOUCH_MIRROR_X true
#define TOUCH_MIRROR_Y false

static const char *TAG = "bsp_touch";

static esp_err_t touch_read_reg(uint8_t reg, uint8_t *data, size_t len)
{
    return i2c_master_write_read_device(TOUCH_I2C_PORT, TOUCH_I2C_ADDR,
                                        &reg, sizeof(reg), data, len,
                                        pdMS_TO_TICKS(TOUCH_TIMEOUT_MS));
}

esp_err_t bsp_touch_init(void)
{
    gpio_config_t rst_conf = {
        .pin_bit_mask = (1ULL << TOUCH_PIN_RST),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&rst_conf), TAG, "touch rst gpio_config failed");

    gpio_config_t int_conf = {
        .pin_bit_mask = (1ULL << TOUCH_PIN_INT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&int_conf), TAG, "touch int gpio_config failed");

    gpio_set_level(TOUCH_PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(TOUCH_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(200));
    /* light-sleep 期间保持 RST 高电平，防 CONFIG_PM_SLP_DISABLE_GPIO 浮空导致触摸芯片复位。*/
    gpio_sleep_sel_dis(TOUCH_PIN_RST);

    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = TOUCH_PIN_SDA,
        .scl_io_num = TOUCH_PIN_SCL,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = TOUCH_I2C_HZ,
        .clk_flags = 0,
    };
    ESP_RETURN_ON_ERROR(i2c_param_config(TOUCH_I2C_PORT, &conf),
                        TAG, "touch i2c_param_config failed");
    ESP_RETURN_ON_ERROR(i2c_driver_install(TOUCH_I2C_PORT, conf.mode, 0, 0, 0),
                        TAG, "touch i2c_driver_install failed");

    uint8_t id = 0;
    ESP_RETURN_ON_ERROR(touch_read_reg(0xA3, &id, sizeof(id)),
                        TAG, "FT6336U not responding");
    ESP_LOGI(TAG, "FT6336U ready: addr=0x%02x id=0x%02x", TOUCH_I2C_ADDR, id);
    return ESP_OK;
}

static void transform_point(uint16_t raw_x, uint16_t raw_y, uint16_t *x, uint16_t *y)
{
    int tx = raw_x;
    int ty = raw_y;

    if (TOUCH_SWAP_XY) {
        int t = tx;
        tx = ty;
        ty = t;
    }
    if (TOUCH_MIRROR_X) tx = TOUCH_OUT_W - 1 - tx;
    if (TOUCH_MIRROR_Y) ty = TOUCH_OUT_H - 1 - ty;

    if (tx < 0) tx = 0;
    if (ty < 0) ty = 0;
    if (tx >= TOUCH_OUT_W) tx = TOUCH_OUT_W - 1;
    if (ty >= TOUCH_OUT_H) ty = TOUCH_OUT_H - 1;
    *x = (uint16_t)tx;
    *y = (uint16_t)ty;
}

bool bsp_touch_read(uint16_t *x, uint16_t *y)
{
    uint8_t data[5] = {0};
    if (touch_read_reg(0x02, data, sizeof(data)) != ESP_OK) {
        return false;
    }

    uint8_t points = data[0] & 0x0F;
    if (points == 0) {
        return false;
    }

    uint16_t raw_x = (uint16_t)(((data[1] & 0x0F) << 8) | data[2]);
    uint16_t raw_y = (uint16_t)(((data[3] & 0x0F) << 8) | data[4]);
    transform_point(raw_x, raw_y, x, y);
    return true;
}
