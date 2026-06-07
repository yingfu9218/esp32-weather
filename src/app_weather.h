#ifndef APP_WEATHER_H
#define APP_WEATHER_H

#include "esp_err.h"

esp_err_t app_weather_init(void);  // 起天气任务 + 注册网络/配置观察者
void app_weather_notify(void);     // 唤醒任务立即重抓

#endif
