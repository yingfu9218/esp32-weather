#include "ui_page5_settings.h"

#include <stdint.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static void row_cb(lv_event_t *e) {
    int t = (int)(intptr_t)lv_event_get_user_data(e);
    if (t == 11) ui_nav_to_async(t);
    else if (t > 0) ui_nav_to(t);
}

typedef struct {
    const lv_image_dsc_t *icon;
    const char *main;
    const char *sub;
    int target;
} srow_t;

#define SROW_COUNT 6
#define SROW_PITCH 50

lv_obj_t *ui_page5_settings_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_label(s, "设置", 210, 24, 60, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);

    srow_t rows[SROW_COUNT] = {
        {&icon_settings_wifi, "WiFi 设置", "连接和管理 WiFi 网络", 6},
        {&icon_settings_sun, "屏幕亮度", "调节屏幕亮度", 8},
        {&icon_settings_service, "音量设置", "调节系统音量", 13},
        {&icon_settings_service, "节能管理", "无操作自动息屏省电", 14},
        {&icon_settings_service, "web管理", "设置web管理密钥", 11},
        {&icon_settings_network, "网络信息", "查看当前网络连接信息", 10},
    };

    /* 列表项已超出一屏，改为可上下滑动的容器（标题/返回键固定在屏上）。*/
    lv_obj_t *cont = lv_obj_create(s);
    lv_obj_remove_style_all(cont);
    lv_obj_set_pos(cont, 0, 48);
    lv_obj_set_size(cont, 480, 272);
    lv_obj_add_flag(cont, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(cont, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(cont, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_bottom(cont, 8, 0);

    for (int i = 0; i < SROW_COUNT; i++) {
        int base = i * SROW_PITCH + 2;  /* 容器内相对坐标 */
        ui_panel(cont, 17, base, 442, 46, 12, C_PANEL, C_BORDER, 1);
        ui_img_size(cont, rows[i].icon, 42, base + 6, 34, 34);
        ui_label(cont, rows[i].main, 104, base + 5, 150, &font_ui_16_600, C_TXT, LV_TEXT_ALIGN_LEFT);
        ui_label(cont, rows[i].sub, 104, base + 28, 220, &font_ui_12_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
        ui_label(cont, "›", 420, base + 9, 20, &font_ui_26_600, C_TXT, LV_TEXT_ALIGN_CENTER);
        ui_hotzone(cont, 28, base - 1, 426, 46, row_cb, (void *)(intptr_t)rows[i].target);
    }
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)5);
    return s;
}
