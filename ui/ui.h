#ifndef UI_H
#define UI_H

#include "lvgl.h"

void ui_init(void);
lv_obj_t *ui_screen_get(int page);
void ui_nav_to(int page);
void ui_nav_to_async(int page);
void ui_back_cb(lv_event_t *e);

// page4 (Claude 页) 显示/隐藏时触发；固件注册以控制抓取
void ui_register_claude_active_cb(void (*cb)(bool active));
// page4 内部在 LOADED/UNLOADED 时调用（未注册则空操作）
void ui_claude_active_notify(bool active);

#endif
