#ifndef APP_TIME_H
#define APP_TIME_H

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

esp_err_t app_time_init(void);  // 注册网络观察者 + 起 1Hz 时钟任务
bool app_time_is_synced(void);
void app_time_register_sync_observer(void (*cb)(void));
void app_time_now_hhmm(char *buf, size_t len);  // 写入 "HH:MM"

#endif
