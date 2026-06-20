#ifndef APP_BRIGHTNESS_H
#define APP_BRIGHTNESS_H

#include <stdbool.h>

#include "esp_err.h"

/* 屏幕亮度服务：
 *  - 开机从 NVS 读取上次亮度（无存档则用默认），应用到背光 PWM，并同步到 page8 UI；
 *  - 注册 page8 交互回调：拖动时实时调光，松手/切换开关时落盘到 NVS。
 * 依赖 bsp_backlight（IO7 PWM）与 app_config（NVS）。须在 lvgl_port_init 之后调用。*/
esp_err_t app_brightness_init(void);

/* 物理按键调用：关闭背光或恢复当前亮度，不修改 NVS 亮度配置。*/
void app_brightness_toggle_screen(void);

/* 显式开/关屏（供节能服务调用）：仅控制背光，不修改 NVS 亮度配置。
 * 关屏后再次开屏会恢复当前亮度等级。*/
void app_brightness_screen_on(void);
void app_brightness_screen_off(void);
bool app_brightness_screen_is_on(void);

#endif
