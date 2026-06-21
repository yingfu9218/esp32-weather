#ifndef APP_WEATHER_H
#define APP_WEATHER_H

#include <stdbool.h>

#include "esp_err.h"

esp_err_t app_weather_init(void);  // 起天气任务 + 注册网络/配置观察者
void app_weather_notify(void);     // 唤醒任务立即重抓
void app_weather_set_paused(bool paused);   // 节能息屏暂停/恢复（恢复时立即重抓）

#endif
