#ifndef APP_AHT20_H
#define APP_AHT20_H

#include <stdbool.h>

#include "esp_err.h"

esp_err_t app_aht20_init(void);
void app_aht20_set_paused(bool paused);   /* 节能息屏暂停采样 */

#endif
