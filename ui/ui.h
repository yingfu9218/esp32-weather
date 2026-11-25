#ifndef UI_H
#define UI_H

#include "lvgl.h"

void ui_init(void);
lv_obj_t *ui_screen_get(int page);
int ui_active_page(void);
void ui_nav_to(int page);
void ui_nav_to_async(int page);
void ui_back_cb(lv_event_t *e);

// page4 (Claude 页) 显示/隐藏时触发；固件注册以控制抓取
void ui_register_claude_active_cb(void (*cb)(bool active));
// page4 内部在 LOADED/UNLOADED 时调用（未注册则空操作）
void ui_claude_active_notify(bool active);

// page18 (Codex 页) 显示/隐藏及刷新热区触发；固件注册以控制抓取
void ui_register_codex_active_cb(void (*cb)(bool active));
void ui_codex_active_notify(bool active);

// page15 (Antigravity 页) 显示/隐藏及刷新热区触发；固件注册以控制抓取
void ui_register_antigravity_active_cb(void (*cb)(bool active));
void ui_antigravity_active_notify(bool active);

// page9（主机监控页）显示/隐藏时触发；固件注册以控制抓取。
void ui_register_host_active_cb(void (*cb)(bool active));
// page9 内部在 LOADED/UNLOADED 或刷新点击时调用（未注册则空操作）。
void ui_host_active_notify(bool active);

// 亮度页（page8）滑块/开关变化时触发；固件注册以应用背光并持久化。
// commit=0：拖动中（仅实时调光，不落盘）；commit=1：松手/开关切换（应保存）。
void ui_register_brightness_cb(void (*cb)(int level, int auto_brightness, int commit));
// page8 内部在交互时调用（未注册则空操作）
void ui_brightness_notify(int level, int auto_brightness, int commit);

// 音量页（page13）滑块变化时触发；commit=0 实时应用，commit=1 保存。
void ui_register_volume_cb(void (*cb)(int level, int commit));
void ui_volume_notify(int level, int commit);

// 节能页（page14）开关/滑块变化时触发；commit=0 拖动中，commit=1 保存。
void ui_register_powersave_cb(void (*cb)(int enabled, int battery_only,
                                         int minutes, int commit));
void ui_powersave_notify(int enabled, int battery_only, int minutes, int commit);

#endif
