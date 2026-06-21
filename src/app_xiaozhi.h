#ifndef APP_XIAOZHI_H
#define APP_XIAOZHI_H

#include <stdbool.h>
#include "esp_err.h"
#include "ui_data.h"

esp_err_t app_xiaozhi_init(void);   // 注册 wifi/config 观察者与 UI 按压回调
void app_xiaozhi_press(void);       // 开始说话（IO1 或图标）
void app_xiaozhi_release(void);     // 结束说话
bool app_xiaozhi_wake_is_allowed(void);
void app_xiaozhi_wake_pause(void);    /* 节能息屏：停唤醒词（按键唤醒） */
void app_xiaozhi_wake_resume(void);   /* 唤醒恢复：重启唤醒词 */
void app_xiaozhi_wake_status_snapshot(bool *initialized, bool *ws_ready,
                                      bool *activating, bool *recording,
                                      bool *tts_playing, xiaozhi_state_t *state);
void app_xiaozhi_wake_trigger(void);

#endif
