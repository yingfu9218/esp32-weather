#ifndef BSP_DISPLAY_H
#define BSP_DISPLAY_H

#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"

#define BSP_LCD_H_RES 480
#define BSP_LCD_V_RES 320

esp_err_t bsp_display_init(esp_lcd_panel_handle_t *out_panel,
                           esp_lcd_panel_io_handle_t *out_io);

/* 重新硬复位并初始化面板（不开显示）。息屏唤醒时用，GRAM 内容会丢失。*/
esp_err_t bsp_display_reinit(esp_lcd_panel_handle_t panel);

#endif
