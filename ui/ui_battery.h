#ifndef UI_BATTERY_H
#define UI_BATTERY_H

#include "lvgl.h"

/* 在指定屏幕右上角（x=398,y=21）附加一枚电池电量图标（battery.pen 切图），
 * 并登记该图标以便 ui_battery_update() 统一刷新所有页面。
 * 由 ui.c 在创建每个页面后集中调用，页面自身逻辑无需改动。*/
void ui_battery_attach(lv_obj_t *screen);

#endif
