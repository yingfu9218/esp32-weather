#include "lvgl_port.h"

#include <stdint.h>

#include "bsp_display.h"
#include "bsp_touch.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "ui.h"

/* 绘制缓冲为 DMA+内部 RAM。内部 DRAM 紧张，缩小行数腾出 DMA 内部 RAM 给
 * WiFi 收发缓冲（避免丢包/局域网连不上）；代价是每帧多几次 flush，影响很小。*/
#define LVGL_BUF_LINES 20
#define LVGL_TICK_MS 2
#define LVGL_TASK_DELAY_MS 5
#define LVGL_TASK_STACK 16384
#define LVGL_TASK_PRIORITY 2

static const char *TAG = "lvgl_port";
static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_panel_io;
static SemaphoreHandle_t s_lvgl_mutex;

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

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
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

static void tick_cb(void *arg)
{
    (void)arg;
    lv_tick_inc(LVGL_TICK_MS);
}

static void lvgl_task(void *arg)
{
    (void)arg;
    while (1) {
        lvgl_port_lock();
        uint32_t delay = lv_timer_handler();
        lvgl_port_unlock();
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

    const esp_timer_create_args_t tick_args = {
        .callback = tick_cb,
        .name = "lvgl_tick",
    };
    esp_timer_handle_t tick_timer = NULL;
    ESP_RETURN_ON_ERROR(esp_timer_create(&tick_args, &tick_timer), TAG, "esp_timer_create failed");
    ESP_RETURN_ON_ERROR(esp_timer_start_periodic(tick_timer, LVGL_TICK_MS * 1000),
                        TAG, "esp_timer_start_periodic failed");

    ui_init();
    lv_screen_load(ui_screen_get(1));

    BaseType_t task_ret = xTaskCreate(lvgl_task, "lvgl", LVGL_TASK_STACK, NULL,
                                      LVGL_TASK_PRIORITY, NULL);
    ESP_RETURN_ON_FALSE(task_ret == pdPASS, ESP_ERR_NO_MEM, TAG, "lvgl task create failed");
    ESP_LOGI(TAG, "LVGL ready");
    return ESP_OK;
}
