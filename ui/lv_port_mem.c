/**
 * @file lv_port_mem.c
 *
 * LVGL 自定义内存分配（LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM）。
 *
 * 固件(ESP32-S3)上把 LVGL 的对象/样式分配导向 PSRAM，腾出稀缺的内部 DRAM
 * 给 WiFi 收发缓冲、websocket/任务栈等（内部堆耗尽会导致建任务失败、丢包、
 * 连接超时）。注意：LCD DMA 绘制缓冲在 lvgl_port.c 单独用
 * heap_caps_malloc(MALLOC_CAP_DMA|INTERNAL) 分配，不走这里，故不受影响。
 *
 * 模拟器(PC)上没有 PSRAM/heap_caps，回退到标准 C malloc。
 */

#include "lvgl.h"

#if LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM

#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#define UI_MEM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#else
#include <stdlib.h>
#endif

void lv_mem_init(void)
{
    return; /* 无需初始化 */
}

void lv_mem_deinit(void)
{
    return; /* 无需反初始化 */
}

lv_mem_pool_t lv_mem_add_pool(void *mem, size_t bytes)
{
    LV_UNUSED(mem);
    LV_UNUSED(bytes);
    return NULL; /* 不支持自定义池 */
}

void lv_mem_remove_pool(lv_mem_pool_t pool)
{
    LV_UNUSED(pool);
    return;
}

void *lv_malloc_core(size_t size)
{
#if defined(ESP_PLATFORM)
    return heap_caps_malloc(size, UI_MEM_CAPS);
#else
    return malloc(size);
#endif
}

void *lv_realloc_core(void *p, size_t new_size)
{
#if defined(ESP_PLATFORM)
    return heap_caps_realloc(p, new_size, UI_MEM_CAPS);
#else
    return realloc(p, new_size);
#endif
}

void lv_free_core(void *p)
{
#if defined(ESP_PLATFORM)
    heap_caps_free(p);
#else
    free(p);
#endif
}

void lv_mem_monitor_core(lv_mem_monitor_t *mon_p)
{
    LV_UNUSED(mon_p); /* 不支持统计 */
    return;
}

lv_result_t lv_mem_test_core(void)
{
    return LV_RESULT_OK; /* 不支持自检 */
}

#endif /* LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM */
