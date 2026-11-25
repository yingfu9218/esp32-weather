#include "ui_page1_menu.h"

#include <stdint.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static void entry_cb(lv_event_t *e) {
    ui_nav_to_async((int)(intptr_t)lv_event_get_user_data(e));
}

static void menu_entry(lv_obj_t *tile, int x, int y, int w, int h, int page) {
    lv_obj_t *entry = ui_hotzone(tile, x, y, w, h, entry_cb, (void *)(intptr_t)page);
    lv_obj_remove_flag(entry, LV_OBJ_FLAG_SCROLLABLE);
}

static void overlay(lv_obj_t *p) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, 0, 0);
    lv_obj_set_size(o, 480, 320);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(o, 0x24, 0);
}

static void page_changed(lv_event_t *e) {
    lv_obj_t *pager = lv_event_get_target(e);
    lv_obj_t *indicator = lv_event_get_user_data(e);
    bool first = lv_obj_get_scroll_x(pager) < 240;
    lv_label_set_text(indicator, first ? "1 / 2" : "2 / 2");
}

lv_obj_t *ui_page1_menu_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_img(s, &background, 0, 0);
    overlay(s);
    ui_img(s, &static_page_1, 0, 0);
    ui_label(s, "菜单首页", 198, 22, 90, &font_ui_18_800, C_TXT, LV_TEXT_ALIGN_CENTER);
    lv_obj_t *pager = lv_tileview_create(s);
    lv_obj_remove_style_all(pager);
    lv_obj_set_size(pager, 480, 320);
    lv_obj_set_scrollbar_mode(pager, LV_SCROLLBAR_MODE_OFF);
    lv_obj_t *first = lv_tileview_add_tile(pager, 0, 0, LV_DIR_RIGHT);
    lv_obj_t *second = lv_tileview_add_tile(pager, 1, 0, LV_DIR_LEFT);
    lv_obj_remove_flag(first, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(second, LV_OBJ_FLAG_SCROLLABLE);

    ui_img(first, &icon_menu_clock, 38, 57);
    ui_img(first, &icon_menu_forecast, 141, 57);
    ui_img(first, &icon_menu_claude, 246, 57);
    ui_img(first, &icon_menu_settings, 351, 57);
    ui_img(first, &icon_menu_host, 38, 203);
    ui_img(first, &icon_menu_codex, 351, 203);
    ui_panel(first, 141, 203, 87, 87, 8, lv_color_hex(0x061A33), lv_color_hex(0x123A5D), 1);
    ui_img_size(first, &xiaozhi_robot_avatar, 160, 218, 49, 49);
    ui_img(first, &icon_menu_antigravity, 246, 203);
    ui_label(first, "天气时钟", 39, 149, 82, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(first, "天气预报", 143, 149, 82, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(first, "Claude Code", 246, 149, 87, &font_ui_13_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(first, "消耗", 246, 171, 87, &font_ui_17_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(first, "设置首页", 351, 149, 87, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(first, "主机监控", 39, 285, 83, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(first, "小智AI", 143, 285, 82, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(first, "Antigravity", 246, 287, 87, &font_ui_14_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(first, "Codex消耗", 351, 285, 87, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    menu_entry(first, 38, 57, 86, 116, 2);
    menu_entry(first, 141, 57, 87, 116, 3);
    menu_entry(first, 246, 57, 87, 128, 4);
    menu_entry(first, 351, 57, 87, 116, 5);
    menu_entry(first, 38, 203, 86, 100, 9);
    menu_entry(first, 141, 203, 87, 100, 12);
    menu_entry(first, 246, 203, 87, 100, 15);
    menu_entry(first, 351, 203, 87, 100, 18);
    ui_panel(second, 38, 57, 86, 87, 8, lv_color_hex(0x061A33), lv_color_hex(0x123A5D), 1);
    ui_panel(second, 61, 70, 40, 60, 8, C_TXT, C_TXT, 0);
    ui_panel(second, 68, 77, 26, 31, 3, lv_color_hex(0x061A33), C_TXT, 0);
    ui_panel(second, 78, 116, 6, 6, 3, lv_color_hex(0x061A33), C_TXT, 0);
    ui_label(second, "LightBox", 38, 149, 86, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    menu_entry(second, 38, 57, 86, 116, 19);

    lv_obj_t *indicator = ui_label(s, "", 192, 306, 96, &font_ui_11_500, C_TXT, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(indicator, "1 / 2");
    lv_obj_add_event_cb(pager, page_changed, LV_EVENT_VALUE_CHANGED, indicator);
    return s;
}
