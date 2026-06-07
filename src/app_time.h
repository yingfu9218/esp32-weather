#ifndef APP_TIME_H
#define APP_TIME_H

#include "esp_err.h"

esp_err_t app_time_init(void);  // 注册网络观察者 + 起 1Hz 时钟任务

#endif
