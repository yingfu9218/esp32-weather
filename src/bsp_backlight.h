#ifndef BSP_BACKLIGHT_H
#define BSP_BACKLIGHT_H

#include "esp_err.h"

/* 屏幕背光控制（原理图 v2）：
 *   3V3 -> 屏内背光 LED -> LEDK -> R5(2.2Ω) -> Q1(AO3400A N-MOS) 漏极
 *   Q1 栅极 = IO7（PWM），R6(10k) 栅极下拉，源极接地。
 * 低边 MOSFET：IO7 占空比越高 -> 导通越强 -> 背光越亮（无需反相）。
 * 用 LEDC 产生 PWM 实现无级调光。*/

/* 初始化 LEDC PWM（IO7），并设到一个安全的初始亮度。*/
esp_err_t bsp_backlight_init(void);

/* 设置亮度，level 取值 5-100（%）。0-4 会被夹到 5，避免全黑看不到屏。*/
void bsp_backlight_set(int level);

/* 直接关闭背光，用于物理屏幕开关；不改变保存的亮度档位。*/
void bsp_backlight_off(void);

#endif
