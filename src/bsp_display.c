#include "bsp_display.h"

#include <stdbool.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_lcd_st7796.h"

#include "bsp_backlight.h"

#define LCD_PIN_RST  9
#define LCD_PIN_CS   10
#define LCD_PIN_MOSI 11
#define LCD_PIN_SCLK 12
#define LCD_PIN_MISO 13
#define LCD_PIN_DC   14

#define LCD_HOST SPI2_HOST
#define LCD_SPI_HZ (20 * 1000 * 1000)
#define LCD_CMD_BITS 8
#define LCD_PARAM_BITS 8
#define LCD_BITS_PER_PIXEL 16
#define LCD_MAX_TRANSFER_BYTES (BSP_LCD_H_RES * 40 * sizeof(uint16_t))

#define LCD_LANDSCAPE_SWAP_XY true
#define LCD_LANDSCAPE_MIRROR_X true
#define LCD_LANDSCAPE_MIRROR_Y true

static const char *TAG = "bsp_display";

/* 硬复位 + 初始化序列 + 横屏方向。不开显示（由调用方决定何时 DISPON）。
 * 开机和息屏唤醒的重初始化共用，保证两条路径配置一致。*/
static esp_err_t panel_configure(esp_lcd_panel_handle_t panel)
{
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "panel reset failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "panel init failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(panel, false), TAG, "invert_color failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_set_gap(panel, 0, 0), TAG, "set_gap failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_swap_xy(panel, LCD_LANDSCAPE_SWAP_XY), TAG, "swap_xy failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_mirror(panel, LCD_LANDSCAPE_MIRROR_X, LCD_LANDSCAPE_MIRROR_Y),
                        TAG, "mirror failed");
    return ESP_OK;
}

/* sdkconfig 开了 CONFIG_PM_SLP_DISABLE_GPIO：auto light-sleep 期间所有 GPIO 被切到
 * "禁用+浮空"的睡眠配置。RST 浮空会被干扰拉低→ST7796 硬复位，CS/SCLK/DC 浮空也会
 * 被当成噪声命令吃进去；唤醒后面板已是复位默认态，DISPON 后只剩白屏。
 * 对 LCD 控制线关闭睡眠切换，让它们在 light-sleep 中保持正常输出电平（RST/CS 高）。*/
static void keep_pins_in_sleep(void)
{
    static const gpio_num_t pins[] = {
        LCD_PIN_RST, LCD_PIN_CS, LCD_PIN_DC, LCD_PIN_SCLK, LCD_PIN_MOSI,
    };
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
        gpio_sleep_sel_dis(pins[i]);
    }
}

esp_err_t bsp_display_reinit(esp_lcd_panel_handle_t panel)
{
    ESP_RETURN_ON_FALSE(panel != NULL, ESP_ERR_INVALID_ARG, TAG, "panel is NULL");
    return panel_configure(panel);
}

esp_err_t bsp_display_init(esp_lcd_panel_handle_t *out_panel,
                           esp_lcd_panel_io_handle_t *out_io)
{
    ESP_RETURN_ON_FALSE(out_panel != NULL, ESP_ERR_INVALID_ARG, TAG, "out_panel is NULL");
    ESP_RETURN_ON_FALSE(out_io != NULL, ESP_ERR_INVALID_ARG, TAG, "out_io is NULL");
    *out_panel = NULL;
    *out_io = NULL;

    ESP_RETURN_ON_ERROR(bsp_backlight_init(), TAG, "backlight init failed");

    spi_bus_config_t buscfg = {
        .mosi_io_num = LCD_PIN_MOSI,
        .miso_io_num = LCD_PIN_MISO,
        .sclk_io_num = LCD_PIN_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_MAX_TRANSFER_BYTES + 8,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_HOST, &buscfg, SPI_DMA_CH_AUTO),
                        TAG, "spi_bus_initialize failed");

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num = LCD_PIN_DC,
        .cs_gpio_num = LCD_PIN_CS,
        .pclk_hz = LCD_SPI_HZ,
        .lcd_cmd_bits = LCD_CMD_BITS,
        .lcd_param_bits = LCD_PARAM_BITS,
        .spi_mode = 0,
        .trans_queue_depth = 10,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST,
                                                 &io_config, &io),
                        TAG, "esp_lcd_new_panel_io_spi failed");

    esp_lcd_panel_handle_t panel = NULL;
    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = LCD_PIN_RST,
        .rgb_endian = LCD_RGB_ENDIAN_BGR,
        .bits_per_pixel = LCD_BITS_PER_PIXEL,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7796(io, &panel_config, &panel),
                        TAG, "esp_lcd_new_panel_st7796 failed");

    ESP_RETURN_ON_ERROR(panel_configure(panel), TAG, "panel configure failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(panel, true), TAG, "display on failed");
    vTaskDelay(pdMS_TO_TICKS(20));

    keep_pins_in_sleep();

    *out_panel = panel;
    *out_io = io;
    ESP_LOGI(TAG, "ST7796 ready: %dx%d landscape", BSP_LCD_H_RES, BSP_LCD_V_RES);
    return ESP_OK;
}
