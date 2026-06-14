#include "ui_page8_brightness.h"

#include <stdint.h>
#include <stdio.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static lv_obj_t *sld, *l_pct, *sw;

static void brightness_label_set(int level) {
    char b[8];
    if (level < 5) level = 5;
    if (level > 100) level = 100;
    snprintf(b, sizeof b, "%d%%", level);
    lv_label_set_text(l_pct, b);
}

static int auto_state(void) {
    return (sw && lv_obj_has_state(sw, LV_STATE_CHECKED)) ? 1 : 0;
}

static void brightness_slider_cb(lv_event_t *e) {
    (void)e;
    int level = (int)lv_slider_get_value(sld);
    brightness_label_set(level);
    ui_brightness_notify(level, auto_state(), 0);  // 拖动中实时调光
}

static void brightness_released_cb(lv_event_t *e) {
    (void)e;
    ui_brightness_notify((int)lv_slider_get_value(sld), auto_state(), 1);  // 松手保存
}

static void auto_switch_cb(lv_event_t *e) {
    (void)e;
    ui_brightness_notify((int)lv_slider_get_value(sld), auto_state(), 1);  // 切换保存
}

void ui_brightness_update(brightness_t *d) {
    int level = d->level;
    if (level < 5) level = 5;
    if (level > 100) level = 100;
    lv_slider_set_value(sld, level, LV_ANIM_OFF);
    brightness_label_set(level);
    if (d->auto_brightness) lv_obj_add_state(sw, LV_STATE_CHECKED);
    else lv_obj_remove_state(sw, LV_STATE_CHECKED);
}

lv_obj_t *ui_page8_brightness_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_panel(s, 22, 85, 426, 84, 18, C_PANEL, C_BORDER, 1);
    ui_panel(s, 22, 184, 426, 101, 18, C_PANEL, C_BORDER, 1);
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_label(s, "屏幕亮度", 176, 24, 140, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_img_size(s, &icon_sun_low, 16, 107, 38, 38);
    ui_img_size(s, &icon_sun_high, 383, 106, 39, 39);
    sld = lv_slider_create(s);
    lv_obj_set_pos(sld, 82, 121);
    lv_obj_set_size(sld, 260, 8);
    lv_slider_set_range(sld, 5, 100);
    lv_obj_set_style_bg_color(sld, lv_color_hex(0x1D3D5D), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sld, lv_color_hex(0x3C9DF0), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sld, lv_color_hex(0xF7F9FF), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sld, 7, LV_PART_KNOB);
    l_pct = ui_label(s, "", 418, 96, 50, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    lv_obj_add_event_cb(sld, brightness_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(sld, brightness_released_cb, LV_EVENT_RELEASED, NULL);
    ui_label(s, "自动亮度", 42, 186, 120, &font_ui_16_600, C_TXT, LV_TEXT_ALIGN_LEFT);
    ui_label(s, "开启后，将根据环境光自动调节屏幕亮度。", 42, 222, 320, &font_ui_15_500, C_TXT2, LV_TEXT_ALIGN_LEFT);
    sw = lv_switch_create(s);
    lv_obj_set_pos(sw, 358, 186);
    lv_obj_set_size(sw, 38, 22);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x24405F), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x3C9DF0), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x8FA0B8), LV_PART_KNOB);
    lv_obj_add_event_cb(sw, auto_switch_cb, LV_EVENT_VALUE_CHANGED, NULL);
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)8);
    brightness_t demo = {70, 0};
    ui_brightness_update(&demo);
    return s;
}
