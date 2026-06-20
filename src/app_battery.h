#ifndef APP_BATTERY_H
#define APP_BATTERY_H

#include <stdbool.h>

#include "esp_err.h"

/* 电池电量监测服务。
 * 硬件（原理图 v2）：
 *   - 电量检测：BAT+ -> R20/R22(100k/100k, 1/2 分压) -> IO8(ADC1_CH7)
 *   - 充电状态：CHG#  = IO45（开漏，低=充电中，需 MCU 内部上拉）
 *   - USB 供电：PGOOD# = IO46（开漏，低=外部电源就绪，需 MCU 内部上拉）
 * 周期采样后通过 ui_battery_update() 刷新所有页面右上角电池图标。*/
esp_err_t app_battery_init(void);

/* 是否处于外部（USB）供电：PGOOD# 为低有效。供节能服务判断供电方式。
 * 未初始化或尚未采样到时默认返回 true（按外部供电处理，避免误息屏）。*/
bool app_battery_on_external_power(void);

#endif
