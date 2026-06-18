#include "ui_page13_volume.h"

#include <stdint.h>
#include <stdio.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static lv_obj_t *sld, *l_pct;

static void volume_label_set(int level) {
    char b[8];
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    snprintf(b, sizeof b, "%d%%", level);
    lv_label_set_text(l_pct, b);
}

static void volume_slider_cb(lv_event_t *e) {
    (void)e;
    int level = (int)lv_slider_get_value(sld);
    volume_label_set(level);
    ui_volume_notify(level, 0);
}

static void volume_released_cb(lv_event_t *e) {
    (void)e;
    ui_volume_notify((int)lv_slider_get_value(sld), 1);
}

void ui_volume_update(volume_t *d) {
    int level = d->level;
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    lv_slider_set_value(sld, level, LV_ANIM_OFF);
    volume_label_set(level);
}

lv_obj_t *ui_page13_volume_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_panel(s, 22, 85, 426, 84, 18, C_PANEL, C_BORDER, 1);
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_label(s, "音量设置", 176, 24, 140, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "0", 42, 107, 22, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "100", 374, 107, 42, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_CENTER);
    sld = lv_slider_create(s);
    lv_obj_set_pos(sld, 82, 121);
    lv_obj_set_size(sld, 260, 8);
    lv_slider_set_range(sld, 0, 100);
    lv_obj_set_style_bg_color(sld, lv_color_hex(0x1D3D5D), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sld, lv_color_hex(0x3C9DF0), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sld, lv_color_hex(0xF7F9FF), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sld, 7, LV_PART_KNOB);
    l_pct = ui_label(s, "", 418, 96, 50, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    lv_obj_add_event_cb(sld, volume_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(sld, volume_released_cb, LV_EVENT_RELEASED, NULL);
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)13);
    volume_t demo = {100};
    ui_volume_update(&demo);
    return s;
}
