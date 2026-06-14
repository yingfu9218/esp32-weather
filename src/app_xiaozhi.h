#ifndef APP_XIAOZHI_H
#define APP_XIAOZHI_H

#include "esp_err.h"

esp_err_t app_xiaozhi_init(void);   // 注册 wifi/config 观察者与 UI 按压回调
void app_xiaozhi_press(void);       // 开始说话（IO1 或图标）
void app_xiaozhi_release(void);     // 结束说话

#endif
