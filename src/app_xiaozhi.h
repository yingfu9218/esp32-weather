#ifndef APP_XIAOZHI_H
#define APP_XIAOZHI_H

#include <stdbool.h>
#include "esp_err.h"
#include "ui_data.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_xiaozhi_init(void);   // 注册 wifi/config 观察者与 UI 按压回调
void app_xiaozhi_press(void);       // 开始说话（IO1 或图标）
void app_xiaozhi_release(void);     // 结束说话
bool app_xiaozhi_wake_is_allowed(void);
bool app_xiaozhi_wake_runtime_should_release(void);
void app_xiaozhi_wake_set_enabled(bool enabled); /* Web 设置：语音唤醒总开关 */
bool app_xiaozhi_wake_get_enabled(void);
void app_xiaozhi_wake_pause(void);    /* 节能息屏：停唤醒词（按键唤醒） */
void app_xiaozhi_wake_resume(void);   /* 唤醒恢复：重启唤醒词 */
void app_xiaozhi_set_suspended(bool suspended); /* 节能息屏：断开/恢复 ws（RF 静默） */
/* 有声书等本地实时音频播放期间独立阻止唤醒词，避免与节能暂停状态互相覆盖。 */
void app_xiaozhi_wake_set_audio_busy(bool busy);
void app_xiaozhi_wake_status_snapshot(bool *initialized, bool *ws_ready,
                                      bool *activating, bool *recording,
                                      bool *tts_playing, xiaozhi_state_t *state);
void app_xiaozhi_wake_trigger(void);

#ifdef __cplusplus
}
#endif

#endif
