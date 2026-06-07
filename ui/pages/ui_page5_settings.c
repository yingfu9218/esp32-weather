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

lv_obj_t *ui_page5_settings_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_img(s, &static_page_5, 0, 0);
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_label(s, "设置", 210, 24, 60, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);

    srow_t rows[4] = {
        {&icon_settings_wifi, "WiFi 设置", "连接和管理 WiFi 网络", 6},
        {&icon_settings_sun, "屏幕亮度", "调节屏幕亮度", 8},
        {&icon_settings_service, "web管理", "设置web管理密钥", 11},
        {&icon_settings_network, "网络信息", "查看当前网络连接信息", 10},
    };
    int iy[4] = {64, 128, 192, 256};
    int my[4] = {67, 131, 195, 259};
    int sy[4] = {92, 156, 220, 284};
    int cy[4] = {69, 133, 197, 261};
    int hy[4] = {52, 116, 180, 244};
    for (int i = 0; i < 4; i++) {
        ui_img_size(s, rows[i].icon, 42, iy[i], 38, 38);
        ui_label(s, rows[i].main, 104, my[i], 150, &font_ui_18_600, C_TXT, LV_TEXT_ALIGN_LEFT);
        ui_label(s, rows[i].sub, 104, sy[i], 220, &font_ui_14_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
        ui_label(s, "›", 420, cy[i], 20, &font_ui_26_600, C_TXT, LV_TEXT_ALIGN_CENTER);
        ui_hotzone(s, 28, hy[i], 426, 56, row_cb, (void *)(intptr_t)rows[i].target);
    }
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)5);
    return s;
}
