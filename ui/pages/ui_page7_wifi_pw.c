#include "ui_page7_wifi_pw.h"

#include <stdint.h>
#include <stdbool.h>

#include "app_wifi.h"
#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static lv_obj_t *l_ssid, *l_enc, *ta_pw, *cb_save, *l_connect, *kb;
static int password_visible;
static int keyboard_upper;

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

static void keyboard_show(void);
static void keyboard_hide(void);

static void toggle_password_cb(lv_event_t *e) {
    (void)e;
    password_visible = !password_visible;
    lv_textarea_set_password_mode(ta_pw, !password_visible);
    lv_obj_add_state(ta_pw, LV_STATE_FOCUSED);
    lv_group_focus_obj(ta_pw);
    keyboard_show();
}

static void connect_cb(lv_event_t *e) {
    (void)e;
    lv_label_set_text(l_connect, "正在连接");
    const char *password = lv_textarea_get_text(ta_pw);
    bool save = lv_obj_has_state(cb_save, LV_STATE_CHECKED);
    app_wifi_connect_selected(password, save);
}

static void keyboard_show(void) {
    if (!kb || !ta_pw) return;
    lv_textarea_set_cursor_pos(ta_pw, LV_TEXTAREA_CURSOR_LAST);
    lv_obj_add_state(ta_pw, LV_STATE_FOCUSED);
    lv_obj_clear_flag(kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(kb);
}

static void keyboard_hide(void) {
    if (!kb) return;
    lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
    if (ta_pw) lv_obj_remove_state(ta_pw, LV_STATE_FOCUSED);
}

static void textarea_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_FOCUSED || code == LV_EVENT_CLICKED) {
        keyboard_show();
    } else if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL) {
        keyboard_hide();
    }
}

static void password_tap_cb(lv_event_t *e) {
    (void)e;
    keyboard_show();
}

static void keyboard_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_VALUE_CHANGED) return;

    uint32_t id = lv_buttonmatrix_get_selected_button(kb);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;

    const char *txt = lv_buttonmatrix_get_button_text(kb, id);
    if (!txt) return;

    if (lv_strcmp(txt, "Del") == 0) {
        lv_textarea_delete_char(ta_pw);
    } else if (lv_strcmp(txt, "OK") == 0) {
        keyboard_hide();
    } else if (lv_strcmp(txt, "ABC") == 0) {
        keyboard_upper = 1;
        lv_buttonmatrix_set_map(kb, kb_upper_map);
    } else if (lv_strcmp(txt, "abc") == 0) {
        keyboard_upper = 0;
        lv_buttonmatrix_set_map(kb, kb_lower_map);
    } else {
        lv_textarea_add_text(ta_pw, txt);
    }
}

void ui_wifi_connect_update(wifi_connect_t *d) {
    lv_label_set_text(l_ssid, d->ssid);
    lv_label_set_text(l_enc, d->enc_type);
    password_visible = d->show_password;
    lv_textarea_set_text(ta_pw, d->password);
    lv_textarea_set_password_mode(ta_pw, !password_visible);
    if (d->save_password) lv_obj_add_state(cb_save, LV_STATE_CHECKED);
    else lv_obj_remove_state(cb_save, LV_STATE_CHECKED);
}

void ui_wifi_connect_status_set(const char *status) {
    lv_label_set_text(l_connect, status ? status : "连接");
}

lv_obj_t *ui_page7_wifi_pw_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_panel(s, 18, 162, 440, 52, 14, lv_color_hex(0x0A1E33), lv_color_hex(0x244668), 1);
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_label(s, "连接到 WiFi", 176, 24, 140, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_img_size(s, &icon_wifi_big, 66, 72, 74, 67);
    /* SSID is dynamic; use the full-GB2312 font_ui_14_500 (same as the WiFi
       list) so Chinese network names render instead of tofu boxes. */
    l_ssid = ui_label(s, "", 157, 86, 160, &font_ui_14_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_enc = ui_label(s, "", 157, 115, 120, &font_ui_14_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
    ui_label(s, "密码", 26, 148, 60, &font_ui_13_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    ta_pw = lv_textarea_create(s);
    lv_obj_set_pos(ta_pw, 30, 166);
    lv_obj_set_size(ta_pw, 372, 48);
    lv_textarea_set_one_line(ta_pw, true);
    lv_textarea_set_max_length(ta_pw, 63);
    lv_textarea_set_password_mode(ta_pw, true);
    lv_obj_set_style_bg_opa(ta_pw, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ta_pw, 0, 0);
    lv_obj_set_style_outline_width(ta_pw, 0, 0);
    lv_obj_set_style_pad_left(ta_pw, 6, 0);
    lv_obj_set_style_pad_right(ta_pw, 6, 0);
    lv_obj_set_style_text_font(ta_pw, &font_ui_18_600, 0);
    lv_obj_set_style_text_color(ta_pw, C_TXT, 0);
    lv_obj_set_style_text_color(ta_pw, C_TXT, LV_PART_CURSOR);
    lv_obj_add_event_cb(ta_pw, textarea_cb, LV_EVENT_ALL, NULL);
    ui_hotzone(s, 30, 162, 370, 52, password_tap_cb, NULL);
    ui_img_size(s, &icon_eye_off, 414, 174, 28, 28);
    ui_hotzone(s, 400, 162, 58, 52, toggle_password_cb, NULL);
    cb_save = lv_checkbox_create(s);
    lv_checkbox_set_text(cb_save, "保存密码");
    lv_obj_set_pos(cb_save, 42, 224);
    lv_obj_set_style_text_font(cb_save, &font_ui_15_500, 0);
    lv_obj_set_style_text_color(cb_save, C_TXT, 0);
    lv_obj_set_style_radius(cb_save, 3, LV_PART_INDICATOR);
    lv_obj_set_style_border_width(cb_save, 0, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(cb_save, lv_color_hex(0x0967F2), LV_PART_INDICATOR | LV_STATE_CHECKED);
    ui_panel(s, 74, 263, 366, 36, 5, lv_color_hex(0x0A63E8), C_BG, 0);
    l_connect = ui_label(s, "连接", 74, 272, 366, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_hotzone(s, 74, 263, 366, 36, connect_cb, NULL);
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)7);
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
    return s;
}
