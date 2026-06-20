#include "ui_page14_powersave.h"

#include <stdint.h>
#include <stdio.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static lv_obj_t *cb_enable, *cb_battery, *sld_min, *l_min;

/* page14 懒创建：固件在开机时就会 ui_powersave_update 推送真实配置，但此时
 * 控件可能尚未创建。先缓存，待创建时套用，避免空指针并保证显示真实配置。*/
static powersave_t s_pending = {0, 1, 10};

static int clamp_min(int m) {
    if (m < 10) m = 10;
    if (m > 60) m = 60;
    return m;
}

static void minutes_label_set(int minutes) {
    char b[48];
    snprintf(b, sizeof b, "%d 分钟无操作进入节能模式", clamp_min(minutes));
    lv_label_set_text(l_min, b);
}

static int enabled_state(void) {
    return lv_obj_has_state(cb_enable, LV_STATE_CHECKED) ? 1 : 0;
}

static int battery_state(void) {
    return lv_obj_has_state(cb_battery, LV_STATE_CHECKED) ? 1 : 0;
}

static void notify(int commit) {
    ui_powersave_notify(enabled_state(), battery_state(),
                        (int)lv_slider_get_value(sld_min), commit);
}

static void cb_changed(lv_event_t *e) {
    (void)e;
    notify(1);
}

static void slider_changed_cb(lv_event_t *e) {
    (void)e;
    minutes_label_set((int)lv_slider_get_value(sld_min));
    notify(0);
}

static void slider_released_cb(lv_event_t *e) {
    (void)e;
    notify(1);
}

void ui_powersave_update(powersave_t *d) {
    s_pending = *d;                 /* 缓存真实配置（页面可能尚未懒创建） */
    if (!cb_enable) return;         /* 控件未创建：留待创建时套用 */
    int minutes = clamp_min(d->minutes);
    if (d->enabled) lv_obj_add_state(cb_enable, LV_STATE_CHECKED);
    else lv_obj_remove_state(cb_enable, LV_STATE_CHECKED);
    if (d->battery_only) lv_obj_add_state(cb_battery, LV_STATE_CHECKED);
    else lv_obj_remove_state(cb_battery, LV_STATE_CHECKED);
    lv_slider_set_value(sld_min, minutes, LV_ANIM_OFF);
    minutes_label_set(minutes);
}

static lv_obj_t *make_checkbox(lv_obj_t *parent, const char *text, int x, int y) {
    lv_obj_t *cb = lv_checkbox_create(parent);
    lv_checkbox_set_text(cb, text);
    lv_obj_set_pos(cb, x, y);
    lv_obj_set_style_text_font(cb, &font_ui_16_600, 0);
    lv_obj_set_style_text_color(cb, C_TXT, 0);
    lv_obj_set_style_bg_color(cb, lv_color_hex(0x24405F), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(cb, lv_color_hex(0x3C9DF0),
                              LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_border_color(cb, C_BORDER, LV_PART_INDICATOR);
    lv_obj_add_event_cb(cb, cb_changed, LV_EVENT_VALUE_CHANGED, NULL);
    return cb;
}

lv_obj_t *ui_page14_powersave_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_label(s, "节能管理", 176, 24, 140, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);

    ui_panel(s, 22, 70, 426, 56, 18, C_PANEL, C_BORDER, 1);
    cb_enable = make_checkbox(s, "开启节能", 42, 88);

    ui_panel(s, 22, 134, 426, 56, 18, C_PANEL, C_BORDER, 1);
    cb_battery = make_checkbox(s, "仅在电池模式", 42, 152);

    ui_panel(s, 22, 198, 426, 92, 18, C_PANEL, C_BORDER, 1);
    l_min = ui_label(s, "", 42, 214, 380, &font_ui_16_600, C_TXT, LV_TEXT_ALIGN_LEFT);
    ui_label(s, "10", 42, 252, 22, &font_ui_15_500, C_TXT2, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "60", 392, 252, 28, &font_ui_15_500, C_TXT2, LV_TEXT_ALIGN_CENTER);
    sld_min = lv_slider_create(s);
    lv_obj_set_pos(sld_min, 82, 262);
    lv_obj_set_size(sld_min, 286, 8);
    lv_slider_set_range(sld_min, 10, 60);
    lv_obj_set_style_bg_color(sld_min, lv_color_hex(0x1D3D5D), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sld_min, lv_color_hex(0x3C9DF0), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sld_min, lv_color_hex(0xF7F9FF), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sld_min, 7, LV_PART_KNOB);
    lv_obj_add_event_cb(sld_min, slider_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(sld_min, slider_released_cb, LV_EVENT_RELEASED, NULL);

    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)14);
    ui_powersave_update(&s_pending);  /* 套用固件已推送的真实配置（含开机同步值） */
    return s;
}
