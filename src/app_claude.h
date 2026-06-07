#ifndef APP_CLAUDE_H
#define APP_CLAUDE_H

#include "esp_err.h"

esp_err_t app_claude_init(void);  // 起任务 + 注册 page4 活跃回调 + 配置观察者

#endif
