#ifndef LVGL_PORT_H
#define LVGL_PORT_H

#include "esp_err.h"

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

#ifdef __cplusplus
}
#endif

#endif
