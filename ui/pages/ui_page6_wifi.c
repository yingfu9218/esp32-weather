#include "ui_page6_wifi.h"

#include <stdint.h>

#include "app_wifi.h"
#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

#define AP_ROW_H 27
#define AP_ROW_W 430

static lv_obj_t *l_cssid, *l_cip, *i_clock, *i_csignal, *s_ap_list;

static void row_cb(lv_event_t *e) {
    int index = (int)(intptr_t)lv_event_get_user_data(e);
    app_wifi_select_ap(index);
}

static void build_ap_rows(wifi_settings_t *d) {
    lv_obj_clean(s_ap_list);
    int count = d->list_count;
    if (count > WIFI_AP_LIST_MAX) count = WIFI_AP_LIST_MAX;
    for (int i = 0; i < count; i++) {
        lv_obj_t *row = lv_obj_create(s_ap_list);
        lv_obj_remove_style_all(row);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(row, 0, i * AP_ROW_H);
        lv_obj_set_size(row, AP_ROW_W, AP_ROW_H);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        ui_img_size(row, &icon_wifi_small, 15, 3, 22, 22);
        /* 16px 字行高约 19，在 27px 行内 y=4 才垂直居中（14px 时是 y=7） */
        ui_label(row, d->list[i].ssid, 56, 4, 290, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
        if (d->list[i].locked) ui_img_size(row, &icon_lock, 362, 4, 18, 18);
        if (d->list[i].signal > 0) ui_img_size(row, &icon_signal, 398, 3, 26, 24);
    }
}

static void refresh_cb(lv_event_t *e) {
    (void)e;
    app_wifi_scan();
}

static void screen_loaded_cb(lv_event_t *e) {
    (void)e;
    app_wifi_refresh_ui();
    app_wifi_scan();
}

void ui_wifi_update(wifi_settings_t *d) {
    lv_label_set_text(l_cssid, d->ssid);
    lv_label_set_text(l_cip, d->ip);
    if (d->locked) lv_obj_clear_flag(i_clock, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(i_clock, LV_OBJ_FLAG_HIDDEN);
    if (d->signal > 0) lv_obj_clear_flag(i_csignal, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(i_csignal, LV_OBJ_FLAG_HIDDEN);
    build_ap_rows(d);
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
    /* SSID is dynamic; font_ui_16_500 carries the full GB2312 set so Chinese
       network names render. Unified across list rows, here, and page 7. */
    l_cssid = ui_label(s, "", 82, 89, 150, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_cip = ui_label(s, "", 82, 110, 150, &font_ui_13_500, C_TXT3, LV_TEXT_ALIGN_LEFT);
    i_clock = ui_img_size(s, &icon_lock, 390, 90, 20, 20);
    i_csignal = ui_img_size(s, &icon_signal, 426, 88, 28, 28);
    ui_label(s, "可用网络", 32, 142, 80, &font_ui_12_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
    s_ap_list = lv_obj_create(s);
    lv_obj_remove_style_all(s_ap_list);
    lv_obj_set_pos(s_ap_list, 22, 164);
    lv_obj_set_size(s_ap_list, AP_ROW_W + 6, 140);
    lv_obj_set_scroll_dir(s_ap_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_ap_list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_width(s_ap_list, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(s_ap_list, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(s_ap_list, C_TXT3, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(s_ap_list, LV_OPA_50, LV_PART_SCROLLBAR);
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)6);
    ui_hotzone(s, 430, 8, 50, 46, refresh_cb, NULL);
    lv_obj_add_event_cb(s, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
    app_wifi_refresh_ui();
    return s;
}
