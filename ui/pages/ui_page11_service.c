#include "ui_page11_service.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "app_config.h"
#include "app_wifi.h"
#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static lv_obj_t *ta_key, *l_status, *l_address, *kb;

static const char * const kb_lower_map[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", "Del", "\n",
    "@", "#", "_", "-", ".", "OK", ""
};

static const char * const kb_upper_map[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", "Del", "\n",
    "@", "#", "_", "-", ".", "OK", ""
};

static lv_obj_t *create_input(lv_obj_t *parent, int y, bool password)
{
    ui_panel(parent, 18, y - 4, 440, 52, 14, lv_color_hex(0x0A1E33), lv_color_hex(0x244668), 1);
    lv_obj_t *ta = lv_textarea_create(parent);
    lv_obj_set_pos(ta, 32, y);
    lv_obj_set_size(ta, 396, 44);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_max_length(ta, 63);
    lv_textarea_set_password_mode(ta, password);
    lv_obj_set_style_bg_opa(ta, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ta, 0, 0);
    lv_obj_set_style_outline_width(ta, 0, 0);
    lv_obj_set_style_pad_left(ta, 6, 0);
    lv_obj_set_style_pad_right(ta, 6, 0);
    lv_obj_set_style_text_font(ta, &font_ui_18_600, 0);
    lv_obj_set_style_text_color(ta, C_TXT, 0);
    lv_obj_set_style_text_color(ta, C_TXT, LV_PART_CURSOR);
    return ta;
}

static void keyboard_show(lv_obj_t *ta)
{
    if (!kb || !ta) return;
    lv_textarea_set_cursor_pos(ta, LV_TEXTAREA_CURSOR_LAST);
    lv_obj_add_state(ta, LV_STATE_FOCUSED);
    lv_obj_clear_flag(kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(kb);
}

static void keyboard_hide(void)
{
    if (ta_key) lv_obj_remove_state(ta_key, LV_STATE_FOCUSED);
    if (kb) lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
}

static void address_label_update(void)
{
    if (!l_address) return;

    char ip[16] = "";
    char text[48];
    if (app_wifi_get_ip(ip, sizeof(ip))) {
        snprintf(text, sizeof(text), "访问地址：http://%s:8080", ip);
    } else {
        snprintf(text, sizeof(text), "访问地址：http://ip:8080");
    }
    lv_label_set_text(l_address, text);
}

static void key_tap_cb(lv_event_t *e)
{
    (void)e;
    keyboard_show(ta_key);
}

static void keyboard_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_VALUE_CHANGED) return;
    uint32_t id = lv_buttonmatrix_get_selected_button(kb);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
    const char *txt = lv_buttonmatrix_get_button_text(kb, id);
    if (!txt) return;

    if (lv_strcmp(txt, "Del") == 0) {
        lv_textarea_delete_char(ta_key);
    } else if (lv_strcmp(txt, "OK") == 0) {
        keyboard_hide();
    } else if (lv_strcmp(txt, "ABC") == 0) {
        lv_buttonmatrix_set_map(kb, kb_upper_map);
    } else if (lv_strcmp(txt, "abc") == 0) {
        lv_buttonmatrix_set_map(kb, kb_lower_map);
    } else {
        lv_textarea_add_text(ta_key, txt);
    }
}

static void save_cb(lv_event_t *e)
{
    (void)e;
    keyboard_hide();
    esp_err_t err = app_config_set_web_key(lv_textarea_get_text(ta_key));
    lv_label_set_text(l_status, err == ESP_OK ? "保存成功" : "保存失败");
}

static void service_load_async_cb(void *user_data)
{
    (void)user_data;
    app_config_t cfg;
    if (app_config_load(&cfg) == ESP_OK) {
        lv_textarea_set_text(ta_key, cfg.web_key);
    }
}

static void screen_loaded_cb(lv_event_t *e)
{
    (void)e;
    keyboard_hide();
    lv_label_set_text(l_status, "");
    address_label_update();
    lv_async_call(service_load_async_cb, NULL);
}

lv_obj_t *ui_page11_service_create(void)
{
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_label(s, "web管理", 170, 24, 150, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);

    ui_label(s, "密钥", 26, 96, 60, &font_ui_13_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    ta_key = create_input(s, 126, true);
    ui_hotzone(s, 26, 120, 410, 58, key_tap_cb, NULL);

    ui_panel(s, 74, 200, 366, 36, 5, lv_color_hex(0x0A63E8), C_BG, 0);
    ui_label(s, "保存", 74, 209, 366, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_hotzone(s, 74, 200, 366, 36, save_cb, NULL);
    l_address = ui_label(s, "访问地址：http://ip:8080", 26, 246, 420, &font_ui_13_500, C_TXT2, LV_TEXT_ALIGN_CENTER);
    l_status = ui_label(s, "", 26, 176, 420, &font_ui_14_500, C_TXT2, LV_TEXT_ALIGN_CENTER);
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)11);

    kb = lv_buttonmatrix_create(s);
    lv_obj_set_pos(kb, 0, 214);
    lv_obj_set_size(kb, 480, 106);
    lv_buttonmatrix_set_map(kb, kb_lower_map);
    lv_obj_set_style_text_font(kb, &font_ui_13_500, 0);
    lv_obj_set_style_bg_color(kb, lv_color_hex(0x06192C), 0);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(kb, lv_color_hex(0x102B47), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(0x0A63E8), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(kb, C_TXT, LV_PART_ITEMS);
    lv_obj_set_style_border_width(kb, 1, LV_PART_ITEMS);
    lv_obj_set_style_border_color(kb, lv_color_hex(0x244668), LV_PART_ITEMS);
    lv_obj_set_style_pad_all(kb, 2, 0);
    lv_obj_set_style_pad_row(kb, 1, 0);
    lv_obj_set_style_pad_column(kb, 1, 0);
    lv_obj_add_event_cb(kb, keyboard_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);

    return s;
}
