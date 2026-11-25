#include "lvgl_port.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "bsp_backlight.h"
#include "bsp_display.h"
#include "bsp_touch.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "ui.h"

/* 绘制缓冲为 DMA+内部 RAM。内部 DRAM 紧张，缩小行数腾出 DMA 内部 RAM 给
 * WiFi 收发缓冲（避免丢包/局域网连不上）；代价是每帧多几次 flush，影响很小。
 * 10 行：开 PM_ENABLE 后约 5-10KB PM/sleep 代码被强制进 IRAM（S3 上不可关，见
 * esp_pm Kconfig 的 PM_SLEEP_FUNC_IN_IRAM），挤占内部堆导致 websocket 任务栈
 * (4096) 无连续内部块、ws 永远连不上。从 20→10 还回 ~9.6KB 内部 RAM 补偿。
 * 6 行：有声书功能后（SDMMC 挂载 + 解码任务）稳态最大连续内部块仅 ~3KB，
 * websocket 栈依旧建不起来、sdmmc 读 PSRAM 目标缓冲所需的内部中转也会失败；
 * 10→6 再还 3.8KB。实测 6 行下 UI 刷新无可感知差异。*/
#define LVGL_BUF_LINES 6
#define LVGL_TASK_DELAY_MS 5
#define LVGL_SUSPEND_DELAY_MS 1000 /* 息屏时 LVGL 轮询间隔：仍周期跑 lv_timer_handler 排空 timer（不堆积→不触发看门狗），
                                    * 但把 CPU 唤醒降到 1Hz 省电。曾是 5Hz——理由是"GRAM 最多 200ms 旧"，现已不需要：
                                    * lvgl_port_resume 在开面板前先跑一轮 lv_timer_handler 刷出最新帧，旧帧不会上屏 */
#define LVGL_TASK_STACK 16384
#define LVGL_TASK_PRIORITY 2

static const char *TAG = "lvgl_port";
static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_panel_io;
static SemaphoreHandle_t s_lvgl_mutex;
static TaskHandle_t s_lvgl_task;
static uint8_t *s_snapshot;
static bool s_snapshot_valid;
static uint16_t s_snapshot_screen;
static volatile bool s_suspended;   /* 息屏低功耗：lvgl_task 据此降频空转 */

void lvgl_port_lock(void)
{
    if (s_lvgl_mutex) {
        xSemaphoreTakeRecursive(s_lvgl_mutex, portMAX_DELAY);
    }
}

void lvgl_port_unlock(void)
{
    if (s_lvgl_mutex) {
        xSemaphoreGiveRecursive(s_lvgl_mutex);
    }
}

void lvgl_port_suspend(void)
{
    /* 息屏：关闭 LCD 面板显示输出（省面板驱动电流），并把 LVGL 任务降频空转。
     * LVGL 任务不能完全停——否则 time_task/battery_task 等持续 lv_async_call 创建
     * 的 timer 会堆积，最终 lv_timer_create 卡死触发任务看门狗崩溃（曾导致息屏十几分
     * 钟后唤醒黑屏）。降频到 5Hz 仍能周期性排空 timer，又把 CPU 唤醒次数砍到 1/40。
     * 唤醒只靠物理按键(app_button 独立 GPIO 轮询)，与 LVGL 频率无关，故无唤醒延迟代价。
     * 背光已由 app_brightness_screen_off 关闭。*/
    lvgl_port_lock();
    esp_lcd_panel_disp_on_off(s_panel, false);
    s_suspended = true;
    lvgl_port_unlock();
}

void lvgl_port_resume(void)
{
    /* 唤醒：恢复 LVGL 满速并开面板。
     * 先重做一遍面板硬复位+初始化：息屏期间芯片反复进出 light-sleep，面板状态
     * 不可信（曾因 RST 浮空被复位，唤醒后 DISPON 只剩白屏）。引脚已在
     * bsp_display 里钉住，这里是兜底——不论面板丢了什么状态，唤醒都能自愈。
     * 复位会清空 GRAM，所以整屏 invalidate 后跑一轮 lv_timer_handler 重绘整帧，
     * 最后才 DISPON，保证亮屏第一眼就是完整新画面。持锁调用，与 lvgl_task 串行。
     * 耗时约 150ms（SLPOUT 等待为主），远低于 5s 任务看门狗。*/
    lvgl_port_lock();
    s_suspended = false;
    bsp_backlight_off();   /* 按键已开始渐亮背光；复位期间面板是白的，先压灭，由调用方画好后再点亮 */
    esp_err_t err = bsp_display_reinit(s_panel);
    if (err != ESP_OK) ESP_LOGE(TAG, "panel reinit failed: %s", esp_err_to_name(err));
    lv_obj_invalidate(lv_screen_active());
    lv_timer_handler();
    esp_lcd_panel_disp_on_off(s_panel, true);
    lvgl_port_unlock();
}

static bool flush_ready_cb(esp_lcd_panel_io_handle_t panel_io,
                           esp_lcd_panel_io_event_data_t *edata,
                           void *user_ctx)
{
    (void)panel_io;
    (void)edata;
    lv_display_t *disp = (lv_display_t *)user_ctx;
    lv_display_flush_ready(disp);
    return false;
}

void lvgl_port_snapshot_enable(bool enable)
{
    lvgl_port_lock();
    if (enable && !s_snapshot) {
        s_snapshot = heap_caps_calloc(1, LVGL_SNAPSHOT_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (s_snapshot) lv_obj_invalidate(lv_screen_active());
    } else if (!enable) {
        free(s_snapshot);
        s_snapshot = NULL;
        s_snapshot_valid = false;
    }
    lvgl_port_unlock();
}

bool lvgl_port_snapshot_copy(uint8_t *out, uint16_t *screen_id)
{
    lvgl_port_lock();
    bool ready = s_snapshot_valid && !s_suspended;
    if (ready) {
        memcpy(out, s_snapshot, LVGL_SNAPSHOT_SIZE);
        *screen_id = s_snapshot_screen;
    }
    lvgl_port_unlock();
    return ready;
}

static void capture_area(lv_display_t *disp, const lv_area_t *area, const uint16_t *px)
{
    if (!s_snapshot) return;
    uint32_t stride = lv_draw_buf_width_to_stride(lv_area_get_width(area), LV_COLOR_FORMAT_RGB565) / 2;
    for (int y = area->y1; y <= area->y2; y++, px += stride) {
        uint8_t *row = s_snapshot + y * LVGL_SNAPSHOT_STRIDE;
        for (int x = area->x1; x <= area->x2; x++) {
            uint16_t rgb = px[x - area->x1];
            unsigned luma = 3 * ((rgb >> 11) & 31) + 3 * ((rgb >> 5) & 63) + (rgb & 31);
            uint8_t mask = 0x80 >> (x & 7);
            if (luma > 155) row[x / 8] |= mask;
            else row[x / 8] &= ~mask;
        }
    }
    if (lv_display_flush_is_last(disp)) {
        int page = ui_active_page();
        s_snapshot_screen = page == 19 ? 8 : page == 2 ? 14 : 0;
        s_snapshot_valid = true;
    }
}

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    capture_area(disp, area, (const uint16_t *)px_map);
    lv_draw_sw_rgb565_swap(px_map, lv_area_get_size(area));

    esp_err_t ret = esp_lcd_panel_draw_bitmap(s_panel,
                                              area->x1, area->y1,
                                              area->x2 + 1, area->y2 + 1,
                                              px_map);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "draw_bitmap failed: %s", esp_err_to_name(ret));
        lv_display_flush_ready(disp);
    }
}

static void touch_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    uint16_t x = 0;
    uint16_t y = 0;
    if (bsp_touch_read(&x, &y)) {
        data->state = LV_INDEV_STATE_PRESSED;
        data->point.x = x;
        data->point.y = y;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

/* 按需 tick：LVGL 主动读 esp_timer 走时，取代固定 2ms 周期 esp_timer。
 * 周期 tick 会每 2ms 把芯片从自动 light-sleep 唤醒、使节能失效；按需读时钟后
 * 息屏期间没有 2ms 定时器搅扰，CPU 才能在 WiFi DTIM 间隙真正睡下去。*/
static uint32_t lvgl_tick_get_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void lvgl_task(void *arg)
{
    (void)arg;
    /* 订阅任务看门狗：本任务是整个 UI 的单点——它持着 lvgl_port_lock() 调
     * lv_timer_handler()，一旦在里面卡死（LVGL 断言、死循环、等不到的锁），递归
     * 互斥锁永不释放，14 个调 lvgl_port_lock 的模块全部连锁堵死：屏幕不再刷新、
     * powersave 的 exit_low_power 跑不到导致面板保持关闭、按键也拿不到锁，
     * 表现就是"黑屏且完全无响应"。配合 CONFIG_ESP_TASK_WDT_PANIC=y，卡死超过
     * CONFIG_ESP_TASK_WDT_TIMEOUT_S 会 panic 重启，至少能自行恢复。
     * 正常一轮最长 33ms，息屏空转 200ms，离 5s 超时有两个数量级余量。*/
    bool wdt_ok = (esp_task_wdt_add(NULL) == ESP_OK);
    if (!wdt_ok) ESP_LOGW(TAG, "task WDT subscribe failed; LVGL 卡死将无法自动恢复");

    while (1) {
        if (wdt_ok) esp_task_wdt_reset();
        lvgl_port_lock();
        uint32_t delay = lv_timer_handler();
        bool suspended = s_suspended;
        lvgl_port_unlock();
        /* 息屏：固定低频空转排空 timer，忽略 lv_timer_handler 返回值。delay 在锁外，
         * 不阻塞 powersave_task / lvgl_port_resume 取锁。*/
        if (suspended) {
            vTaskDelay(pdMS_TO_TICKS(LVGL_SUSPEND_DELAY_MS));
            continue;
        }
        if (delay < LVGL_TASK_DELAY_MS) delay = LVGL_TASK_DELAY_MS;
        if (delay > 33) delay = 33;
        vTaskDelay(pdMS_TO_TICKS(delay));
    }
}

esp_err_t lvgl_port_init(void)
{
    ESP_RETURN_ON_ERROR(bsp_display_init(&s_panel, &s_panel_io), TAG, "display init failed");
    ESP_RETURN_ON_ERROR(bsp_touch_init(), TAG, "touch init failed");

    lv_init();
    lv_tick_set_cb(lvgl_tick_get_ms);   /* 按需 tick，免去 2ms 周期定时器（见 lvgl_tick_get_ms）*/
    s_lvgl_mutex = xSemaphoreCreateRecursiveMutex();
    ESP_RETURN_ON_FALSE(s_lvgl_mutex != NULL, ESP_ERR_NO_MEM, TAG, "LVGL mutex create failed");

    lv_display_t *disp = lv_display_create(BSP_LCD_H_RES, BSP_LCD_V_RES);
    ESP_RETURN_ON_FALSE(disp != NULL, ESP_ERR_NO_MEM, TAG, "lv_display_create failed");
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);

    const size_t buf_size = BSP_LCD_H_RES * LVGL_BUF_LINES * sizeof(lv_color_t);
    void *buf1 = heap_caps_malloc(buf_size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    ESP_RETURN_ON_FALSE(buf1 != NULL, ESP_ERR_NO_MEM, TAG, "LVGL draw buffer alloc failed");
    lv_display_set_buffers(disp, buf1, NULL, buf_size, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);

    const esp_lcd_panel_io_callbacks_t lcd_cbs = {
        .on_color_trans_done = flush_ready_cb,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_register_event_callbacks(s_panel_io, &lcd_cbs, disp),
                        TAG, "register LCD callbacks failed");

    lv_indev_t *indev = lv_indev_create();
    ESP_RETURN_ON_FALSE(indev != NULL, ESP_ERR_NO_MEM, TAG, "lv_indev_create failed");
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(indev, disp);
    lv_indev_set_read_cb(indev, touch_cb);

    ui_init();
    lv_screen_load(ui_screen_get(1));

    BaseType_t task_ret = xTaskCreate(lvgl_task, "lvgl", LVGL_TASK_STACK, NULL,
                                      LVGL_TASK_PRIORITY, &s_lvgl_task);
    ESP_RETURN_ON_FALSE(task_ret == pdPASS, ESP_ERR_NO_MEM, TAG, "lvgl task create failed");
    ESP_LOGI(TAG, "LVGL ready");
    return ESP_OK;
}
