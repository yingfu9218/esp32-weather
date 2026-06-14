#ifndef APP_HOST_MONITOR_H
#define APP_HOST_MONITOR_H

#include "esp_err.h"

esp_err_t app_host_monitor_init(void);
void app_host_monitor_notify(void);

#endif
