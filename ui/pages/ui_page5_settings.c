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
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_label(s, "设置", 210, 24, 60, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);

    srow_t rows[5] = {
        {&icon_settings_wifi, "WiFi 设置", "连接和管理 WiFi 网络", 6},
        {&icon_settings_sun, "屏幕亮度", "调节屏幕亮度", 8},
        {&icon_settings_service, "音量设置", "调节系统音量", 13},
        {&icon_settings_service, "web管理", "设置web管理密钥", 11},
        {&icon_settings_network, "网络信息", "查看当前网络连接信息", 10},
    };
    int py[5] = {50, 100, 150, 200, 250};
    int iy[5] = {56, 106, 156, 206, 256};
    int my[5] = {55, 105, 155, 205, 255};
    int sy[5] = {78, 128, 178, 228, 278};
    int cy[5] = {59, 109, 159, 209, 259};
    int hy[5] = {49, 99, 149, 199, 249};
    for (int i = 0; i < 5; i++) {
        ui_panel(s, 17, py[i], 442, 46, 12, C_PANEL, C_BORDER, 1);
        ui_img_size(s, rows[i].icon, 42, iy[i], 34, 34);
        ui_label(s, rows[i].main, 104, my[i], 150, &font_ui_16_600, C_TXT, LV_TEXT_ALIGN_LEFT);
        ui_label(s, rows[i].sub, 104, sy[i], 220, &font_ui_12_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
        ui_label(s, "›", 420, cy[i], 20, &font_ui_26_600, C_TXT, LV_TEXT_ALIGN_CENTER);
        ui_hotzone(s, 28, hy[i], 426, 46, row_cb, (void *)(intptr_t)rows[i].target);
    }
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)5);
    return s;
}
