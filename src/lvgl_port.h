#ifndef LVGL_PORT_H
#define LVGL_PORT_H

#include <stdbool.h>
#include <stdint.h>
#include "bsp_display.h"
#include "esp_err.h"

#define LVGL_SNAPSHOT_STRIDE ((BSP_LCD_H_RES + 7) / 8)
#define LVGL_SNAPSHOT_SIZE (LVGL_SNAPSHOT_STRIDE * BSP_LCD_V_RES)

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t lvgl_port_init(void);
void lvgl_port_lock(void);
void lvgl_port_unlock(void);

/* 协作式暂停/恢复：节能息屏时停掉 LVGL 渲染并关闭 LCD 面板；唤醒时恢复。
 * 内部在持递归锁时操作，绝不 vTaskSuspend（会与持锁的 lvgl_task 死锁）。*/
void lvgl_port_suspend(void);
void lvgl_port_resume(void);

// 只在有投屏订阅时采集，快照为 MSB-first I1（0 黑，1 白）。
void lvgl_port_snapshot_enable(bool enable);
bool lvgl_port_snapshot_copy(uint8_t *out, uint16_t *screen_id);

#ifdef __cplusplus
}
#endif

#endif
