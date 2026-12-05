#ifndef APP_POWERSAVE_H
#define APP_POWERSAVE_H

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 节能服务：开启后在「节能模式」下，长时间无操作自动息屏（复用背光开关）。
 *  - 节能模式判定：enabled 且（battery_only ? 当前为电池供电 : 始终）。
 *  - 无操作 = 无触摸、无 IO1 录音、无小智页录音、无语音唤醒。
 *  - 唤醒（IO38 / 录音 / 语音唤醒）由对应模块调用 notify_activity 重置计时。
 * 依赖 app_brightness（背光）、app_battery（供电方式）、app_config（NVS）。
 * 须在 lvgl_port_init、app_brightness_init 之后调用。*/
esp_err_t app_powersave_init(void);

/* 记录一次用户活动（重置无操作计时）。线程安全，可在任意任务上下文调用。*/
void app_powersave_notify_activity(void);

/* 实时本地音频播放期间临时提升到 240MHz 并禁止 light-sleep；停止后恢复
 * 亮屏 160MHz / 息屏 DFS 的原节能策略。线程安全。 */
void app_powersave_set_audio_playback(int active);

/* 每日定时息屏设置（Web 管理页读写，线程安全）。
 * 到点时仅在屏幕亮着时触发一次息屏，已息屏则跳过；当天不重复触发。*/
void app_powersave_get_sched_off(int *enabled, int *hour, int *minute);
void app_powersave_set_sched_off(int enabled, int hour, int minute);

#ifdef __cplusplus
}
#endif

#endif
