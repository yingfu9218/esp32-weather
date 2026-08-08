/**
 * @file lv_port_mem.c
 *
 * LVGL 自定义内存分配（LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM）。
 *
 * 固件(ESP32-S3)上给 LVGL 开一个独占的私有堆：启动时从 PSRAM 取一整块，用
 * ESP-IDF 的 multi_heap 在上面自建堆，之后 LVGL 的所有分配都只在这块里进出。
 *
 * 为什么要独占堆，而不是像从前那样直接转发到 heap_caps_malloc(PSRAM)：
 * 转发方案下 LVGL 的大量小块分配（对象/样式/label 文本）和 WiFi、
 * esp_http_client、cJSON、opus 帧的大块分配挤在同一个 PSRAM 堆里互相打散
 * （sdkconfig 里 SPIRAM_MALLOC_ALWAYSINTERNAL=0，几乎所有分配都优先落 PSRAM）。
 * 长时间对话后堆的 free_size 仍然很大、largest_free_block 却掉到连一个气泡对象
 * 都分不出来，lv_malloc 返回 NULL，LV_ASSERT_MALLOC 触发——在改掉
 * LV_ASSERT_HANDLER 之前那就是永久死锁（见 lv_assert_handler.h）。
 * 独占堆让 LVGL 的碎片自成一体：既不被别人打散，也不会被别人耗尽。
 *
 * 池给小了不会变成崩溃：池满时 lv_malloc_core 自动退回通用 PSRAM 堆（也就是
 * 今天的行为），free/realloc 靠地址区间判断指针来自哪边。所以 UI_POOL_BYTES
 * 估偏小只是退化，不是故障。
 *
 * 注意：LCD DMA 绘制缓冲在 lvgl_port.c 单独用
 * heap_caps_malloc(MALLOC_CAP_DMA|INTERNAL) 分配，不走这里，故不受影响。
 *
 * 模拟器(PC)上没有 PSRAM/heap_caps，回退到标准 C malloc。
 */

#include "lvgl.h"

#if LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM

#if defined(ESP_PLATFORM)

#include "esp_heap_caps.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "multi_heap.h"

#define UI_MEM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

/* LVGL 独占堆的大小。
 *
 * 稳态用量大头是 12 个页面在 ui_init() 里全部预创建的对象树、图像缓存，以及
 * 绘制时临时申请的 layer 缓冲（全屏 480x320 RGB565 一块就 300KB）。1.5MB 是
 * 按此估的、留了 2~3 倍余量的值，没有实测水位背书。
 *
 * 怎么调：开机第一行日志 "lvgl heap:" 给出池是否建起来、以及建池后 PSRAM 还剩
 * 多少；app_xiaozhi 每 8 条消息打印的 lvgl_pool_free/used/frag 是这块池的水位。
 * used 长期低于 20% 可下调，接近 80% 应上调。若日志出现 "pool exhausted"，说明
 * 已经在退回通用堆，隔离失效，必须上调。*/
#define UI_POOL_BYTES (1536 * 1024)

static multi_heap_handle_t s_heap;      /* NULL = 没建起来，全程走通用堆 */
static uint8_t *s_pool;                 /* 池首地址，用于判断指针归属 */
static size_t s_pool_size;

/* multi_heap 自己在每次 malloc/free 里加这把锁（multi_heap_set_lock），语义和
 * 类型与 IDF 通用堆用的完全一致（multi_heap_lock_t 即 portMUX_TYPE）。
 * 交给它比在外面包一层互斥量更省：临界区只覆盖堆结构操作本身。
 * 必须加——LVGL 虽有 lvgl_port_lock() 约定，但那是 UI 侧的约定，堆结构被并发
 * 破坏是静默的，出事时现场已经没了。*/
static portMUX_TYPE s_heap_lock = portMUX_INITIALIZER_UNLOCKED;

static inline bool in_pool(const void *p)
{
    return s_pool && (const uint8_t *)p >= s_pool && (const uint8_t *)p < s_pool + s_pool_size;
}

void lv_mem_init(void)
{
    if (s_heap) return;

    s_pool = heap_caps_malloc(UI_POOL_BYTES, UI_MEM_CAPS);
    if (s_pool) {
        s_pool_size = UI_POOL_BYTES;
        s_heap = multi_heap_register(s_pool, s_pool_size);
        if (s_heap) {
            multi_heap_set_lock(s_heap, &s_heap_lock);
        } else {
            /* 块拿到了但建不了堆（只可能是尺寸太小），还回去 */
            heap_caps_free(s_pool);
            s_pool = NULL;
            s_pool_size = 0;
        }
    }

    /* 此时 esp_log 未必可用（lv_init 在 app_main 很早），故用 esp_rom_printf。
     * 建不起来不是致命错误：所有分配退回通用 PSRAM 堆，也就是本次改动之前的
     * 行为，UI 照常工作，只是没有了碎片隔离。*/
    esp_rom_printf("lvgl heap: pool=%uKB %s psram_free=%u psram_largest=%u\n",
                   (unsigned)(UI_POOL_BYTES / 1024),
                   s_heap ? "ok" : "FAILED->shared psram heap",
                   (unsigned)heap_caps_get_free_size(UI_MEM_CAPS),
                   (unsigned)heap_caps_get_largest_free_block(UI_MEM_CAPS));
}

void lv_mem_deinit(void)
{
    return; /* 池随进程存活，无需反初始化 */
}

lv_mem_pool_t lv_mem_add_pool(void *mem, size_t bytes)
{
    LV_UNUSED(mem);
    LV_UNUSED(bytes);
    return NULL; /* 不支持追加池 */
}

void lv_mem_remove_pool(lv_mem_pool_t pool)
{
    LV_UNUSED(pool);
    return;
}

void *lv_malloc_core(size_t size)
{
    if (s_heap) {
        void *p = multi_heap_malloc(s_heap, size);
        if (p) return p;
        /* 池满：退回通用堆而不是返回 NULL。返回 NULL 会触发 LV_ASSERT_MALLOC，
         * 那是要重启的；退化到共享堆只是丢掉隔离效果。 */
        esp_rom_printf("lvgl heap: pool exhausted (want=%u), falling back; raise UI_POOL_BYTES\n",
                       (unsigned)size);
    }
    return heap_caps_malloc(size, UI_MEM_CAPS);
}

void *lv_realloc_core(void *p, size_t new_size)
{
    if (!p) return lv_malloc_core(new_size);

    if (in_pool(p)) {
        void *np = multi_heap_realloc(s_heap, p, new_size);
        if (np) return np;
        /* 池里扩不动：搬到通用堆。原块大小按分配时的实际大小取，拷贝取两者较小值。 */
        size_t old_size = multi_heap_get_allocated_size(s_heap, p);
        np = heap_caps_malloc(new_size, UI_MEM_CAPS);
        if (!np) return NULL;
        lv_memcpy(np, p, old_size < new_size ? old_size : new_size);
        multi_heap_free(s_heap, p);
        return np;
    }
    return heap_caps_realloc(p, new_size, UI_MEM_CAPS);
}

void lv_free_core(void *p)
{
    if (in_pool(p)) multi_heap_free(s_heap, p);
    else heap_caps_free(p);
}

void lv_mem_monitor_core(lv_mem_monitor_t *mon_p)
{
    lv_memzero(mon_p, sizeof(*mon_p));
    if (!s_heap) return;   /* 没建池时不报共享堆的数，避免把别人的碎片算到 LVGL 头上 */

    multi_heap_info_t info;
    multi_heap_get_info(s_heap, &info);

    mon_p->total_size = s_pool_size;
    mon_p->free_cnt = info.free_blocks;
    mon_p->free_size = info.total_free_bytes;
    mon_p->free_biggest_size = info.largest_free_block;
    mon_p->used_cnt = info.allocated_blocks;
    mon_p->max_used = s_pool_size - info.minimum_free_bytes;
    mon_p->used_pct = (uint8_t)(100 - (info.total_free_bytes * 100) / s_pool_size);
    /* 碎片度：最大空闲块占全部空闲的比例越低越碎 */
    mon_p->frag_pct = info.total_free_bytes
        ? (uint8_t)(100 - (info.largest_free_block * 100) / info.total_free_bytes)
        : 0;
}

lv_result_t lv_mem_test_core(void)
{
    if (!s_heap) return LV_RESULT_OK;
    return multi_heap_check(s_heap, true) ? LV_RESULT_OK : LV_RESULT_INVALID;
}

#else /* !ESP_PLATFORM —— 模拟器 */

#include <stdlib.h>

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
    return malloc(size);
}

void *lv_realloc_core(void *p, size_t new_size)
{
    return realloc(p, new_size);
}

void lv_free_core(void *p)
{
    free(p);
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

#endif /* ESP_PLATFORM */

#endif /* LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM */
