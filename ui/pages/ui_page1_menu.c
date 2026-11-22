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
    /* Antigravity 入口使用 LVGL 通用图形绘制，避免新增位图资源。 */
    ui_panel(s, 246, 203, 87, 87, 8, lv_color_hex(0x061A33), lv_color_hex(0x123A5D), 1);
    {
        lv_obj_t *arc = lv_arc_create(s);
        lv_obj_remove_style_all(arc);
        lv_obj_set_pos(arc, 263, 220);
        lv_obj_set_size(arc, 53, 53);
        lv_arc_set_bg_angles(arc, 0, 360);
        lv_arc_set_angles(arc, 205, 115);
        lv_obj_set_style_arc_width(arc, 4, LV_PART_MAIN);
        lv_obj_set_style_arc_color(arc, lv_color_hex(0x17385B), LV_PART_MAIN);
        lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc, 4, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(arc, lv_color_hex(0x38BDF8), LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    }
    ui_label(s, "A", 246, 232, 87, &font_ui_26_700, lv_color_hex(0x70E6FF), LV_TEXT_ALIGN_CENTER);
    ui_label(s, "天气时钟", 39, 149, 82, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "天气预报", 143, 149, 82, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "Claude Code", 246, 149, 87, &font_ui_13_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "消耗", 246, 171, 87, &font_ui_17_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "设置首页", 351, 149, 87, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "主机监控", 39, 285, 83, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "小智AI", 143, 285, 82, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "Antigravity", 246, 287, 87, &font_ui_14_700, C_TXT, LV_TEXT_ALIGN_CENTER);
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
