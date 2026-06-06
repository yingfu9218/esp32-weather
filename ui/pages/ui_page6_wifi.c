#include "ui_page6_wifi.h"

#include <stdint.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static lv_obj_t *l_cssid, *l_cip, *l_name[5];

static void row_cb(lv_event_t *e) {
    (void)e;
    ui_nav_to(7);
}

void ui_wifi_update(wifi_settings_t *d) {
    lv_label_set_text(l_cssid, d->ssid);
    lv_label_set_text(l_cip, d->ip);
    for (int i = 0; i < 5; i++) {
        lv_label_set_text(l_name[i], i < d->list_count ? d->list[i].ssid : "");
    }
}

lv_obj_t *ui_page6_wifi_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_panel(s, 17, 50, 442, 72, 16, C_PANEL, C_BORDER, 1);
    ui_panel(s, 17, 140, 442, 171, 16, C_PANEL, C_BORDER, 1);
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_img_size(s, &icon_refresh, 438, 14, 30, 30);
    ui_label(s, "WiFi 设置", 190, 24, 120, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "已连接", 32, 70, 60, &font_ui_11_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
    ui_img_size(s, &icon_wifi_connected, 33, 82, 38, 38);
    l_cssid = ui_label(s, "", 82, 89, 150, &font_ui_15_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_cip = ui_label(s, "", 82, 110, 150, &font_ui_13_500, C_TXT3, LV_TEXT_ALIGN_LEFT);
    ui_img_size(s, &icon_lock, 390, 90, 20, 20);
    ui_img_size(s, &icon_signal, 426, 88, 28, 28);
    ui_label(s, "可用网络", 32, 142, 80, &font_ui_12_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
    int ry[5] = {166, 190, 214, 238, 262};
    for (int i = 0; i < 5; i++) {
        ui_img_size(s, &icon_wifi_small, 35, ry[i], 22, 22);
        l_name[i] = ui_label(s, "", 76, ry[i] + 4, 170, &font_ui_14_500, C_TXT, LV_TEXT_ALIGN_LEFT);
        ui_img_size(s, &icon_lock, 390, ry[i], 18, 18);
        ui_img_size(s, &icon_signal, 427, ry[i] - 1, 26, 24);
        ui_hotzone(s, 28, ry[i] - 6, 424, 24, row_cb, NULL);
    }
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)6);
    wifi_settings_t demo = {"MyHome_5G", "192.168.1.100", 1, 4,
                            {{"Office_5G", 1, 4},
                             {"ChinaNet-7XJ3", 1, 3},
                             {"TP-LINK_8F6E", 1, 3},
                             {"Guest_WiFi", 0, 2},
                             {"CMCC-2.4G", 1, 2}},
                            5};
    ui_wifi_update(&demo);
    return s;
}
