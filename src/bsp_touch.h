#ifndef BSP_TOUCH_H
#define BSP_TOUCH_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

esp_err_t bsp_touch_init(void);
bool bsp_touch_read(uint16_t *x, uint16_t *y);

#endif
