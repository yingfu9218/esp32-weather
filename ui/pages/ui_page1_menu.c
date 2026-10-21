#include "ui_page1_menu.h"

#include <stdint.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static void entry_cb(lv_event_t *e) {
    ui_nav_to((int)(intptr_t)lv_event_get_user_data(e));
}

static void overlay(lv_obj_t *p) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, 0, 0);
    lv_obj_set_size(o, 480, 320);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(o, 0x24, 0);
}

lv_obj_t *ui_page1_menu_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_img(s, &background, 0, 0);
    overlay(s);
    ui_img(s, &static_page_1, 0, 0);
    ui_label(s, "菜单首页", 198, 22, 90, &font_ui_18_800, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_img(s, &icon_menu_clock, 38, 57);
    ui_img(s, &icon_menu_forecast, 141, 57);
    ui_img(s, &icon_menu_claude, 246, 57);
    ui_img(s, &icon_menu_settings, 351, 57);
    ui_img(s, &icon_menu_host, 38, 203);
    ui_img(s, &icon_menu_codex, 351, 203);
    ui_panel(s, 141, 203, 87, 87, 8, lv_color_hex(0x061A33), lv_color_hex(0x123A5D), 1);
    ui_img_size(s, &xiaozhi_robot_avatar, 160, 218, 49, 49);
    /* 有声书入口使用 LVGL 通用图形绘制，避免新增一张只用于菜单的位图。 */
    ui_panel(s, 246, 203, 87, 87, 8, lv_color_hex(0x061A33), lv_color_hex(0x123A5D), 1);
    ui_panel(s, 268, 220, 12, 50, 4, lv_color_hex(0x25F4FF), lv_color_hex(0x25F4FF), 0);
    ui_panel(s, 279, 220, 34, 50, 5, lv_color_hex(0x0B2038), lv_color_hex(0x70E6FF), 2);
    ui_panel(s, 287, 235, 18, 3, 1, lv_color_hex(0xCAD5E4), lv_color_hex(0), 0);
    ui_panel(s, 287, 245, 14, 3, 1, lv_color_hex(0x8295AF), lv_color_hex(0), 0);
    ui_label(s, "天气时钟", 39, 149, 82, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "天气预报", 143, 149, 82, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "Claude Code", 246, 149, 87, &font_ui_13_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "消耗", 246, 171, 87, &font_ui_17_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "设置首页", 351, 149, 87, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "主机监控", 39, 285, 83, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "小智AI", 143, 285, 82, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "有声书", 246, 285, 87, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "Codex消耗", 351, 285, 87, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_hotzone(s, 38, 57, 86, 116, entry_cb, (void *)(intptr_t)2);
    ui_hotzone(s, 141, 57, 87, 116, entry_cb, (void *)(intptr_t)3);
    ui_hotzone(s, 246, 57, 87, 128, entry_cb, (void *)(intptr_t)4);
    ui_hotzone(s, 351, 57, 87, 116, entry_cb, (void *)(intptr_t)5);
    ui_hotzone(s, 38, 203, 86, 100, entry_cb, (void *)(intptr_t)9);
    ui_hotzone(s, 141, 203, 87, 100, entry_cb, (void *)(intptr_t)12);
    ui_hotzone(s, 246, 203, 87, 100, entry_cb, (void *)(intptr_t)15);
    ui_hotzone(s, 351, 203, 87, 100, entry_cb, (void *)(intptr_t)18);
    return s;
}
