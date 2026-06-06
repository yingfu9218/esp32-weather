#include "ui_page7_wifi_pw.h"

#include <stdint.h>
#include <string.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static lv_obj_t *l_ssid, *l_enc, *l_pw, *cb_save;

void ui_wifi_connect_update(wifi_connect_t *d) {
    lv_label_set_text(l_ssid, d->ssid);
    lv_label_set_text(l_enc, d->enc_type);
    if (d->show_password) {
        lv_label_set_text(l_pw, d->password);
    } else {
        char dots[64];
        int n = (int)strlen(d->password);
        if (n <= 0) n = 10;
        if (n > 20) n = 20;
        char *p = dots;
        for (int i = 0; i < n; i++) {
            memcpy(p, "\xE2\x80\xA2", 3);
            p += 3;
        }
        *p = '\0';
        lv_label_set_text(l_pw, dots);
    }
    if (d->save_password) lv_obj_add_state(cb_save, LV_STATE_CHECKED);
    else lv_obj_remove_state(cb_save, LV_STATE_CHECKED);
}

lv_obj_t *ui_page7_wifi_pw_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_panel(s, 18, 162, 440, 52, 14, lv_color_hex(0x0A1E33), lv_color_hex(0x244668), 1);
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_label(s, "连接到 WiFi", 176, 24, 140, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_img_size(s, &icon_wifi_big, 66, 72, 74, 67);
    l_ssid = ui_label(s, "", 157, 86, 160, &font_ui_18_600, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_enc = ui_label(s, "", 157, 115, 120, &font_ui_14_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
    ui_label(s, "密码", 26, 148, 60, &font_ui_13_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_pw = ui_label(s, "", 36, 182, 160, &font_ui_18_600, C_TXT, LV_TEXT_ALIGN_LEFT);
    ui_img_size(s, &icon_eye_off, 414, 174, 28, 28);
    cb_save = lv_checkbox_create(s);
    lv_checkbox_set_text(cb_save, "保存密码");
    lv_obj_set_pos(cb_save, 42, 224);
    lv_obj_set_style_text_font(cb_save, &font_ui_15_500, 0);
    lv_obj_set_style_text_color(cb_save, C_TXT, 0);
    lv_obj_set_style_radius(cb_save, 3, LV_PART_INDICATOR);
    lv_obj_set_style_border_width(cb_save, 0, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(cb_save, lv_color_hex(0x0967F2), LV_PART_INDICATOR | LV_STATE_CHECKED);
    ui_panel(s, 74, 263, 366, 36, 5, lv_color_hex(0x0A63E8), C_BG, 0);
    ui_label(s, "连接", 74, 272, 366, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)7);
    wifi_connect_t demo = {"Office_5G", "WPA2/WPA3", "0123456789", 0, 1};
    ui_wifi_connect_update(&demo);
    return s;
}
