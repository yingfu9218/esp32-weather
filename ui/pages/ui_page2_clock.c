#include "ui_page2_clock.h"

#include <stdint.h>
#include <stdio.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static lv_obj_t *l_city, *l_date, *l_week, *l_time, *l_wx, *l_temp, *l_feel, *l_hum, *i_wx;

static void overlay(lv_obj_t *p) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, 0, 0);
    lv_obj_set_size(o, 480, 320);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(o, 0x24, 0);
}

void ui_clock_update(weather_clock_data_t *d) {
    char b[32];
    lv_label_set_text(l_city, d->city);
    lv_label_set_text(l_date, d->date);
    lv_label_set_text(l_week, d->weekday);
    lv_label_set_text(l_time, d->time_str);
    lv_label_set_text(l_wx, d->weather);
    snprintf(b, sizeof b, "%d°C", d->temperature);
    lv_label_set_text(l_temp, b);
    snprintf(b, sizeof b, "室外 %d°C", d->outdoor_temperature);
    lv_label_set_text(l_feel, b);
    snprintf(b, sizeof b, "%d%%", d->humidity);
    lv_label_set_text(l_hum, b);
    lv_image_set_src(i_wx, ui_weather_icon(d->icon));
}

void ui_clock_sensor_update(int temperature, int humidity) {
    char b[32];
    if (!l_temp || !l_hum) return;

    snprintf(b, sizeof b, "%d°C", temperature);
    lv_label_set_text(l_temp, b);
    snprintf(b, sizeof b, "%d%%", humidity);
    lv_label_set_text(l_hum, b);
}

void ui_clock_weather_update(const char *weather_text, weather_icon_t icon, int outdoor_temperature) {
    char b[32];
    if (!l_wx || !i_wx || !l_feel) return;
    lv_label_set_text(l_wx, weather_text);
    lv_image_set_src(i_wx, ui_weather_icon(icon));
    snprintf(b, sizeof b, "室外 %d°C", outdoor_temperature);
    lv_label_set_text(l_feel, b);
}

void ui_clock_time_update(const char *date, const char *weekday, const char *time_str) {
    if (!l_date || !l_week || !l_time) return;
    lv_label_set_text(l_date, date);
    lv_label_set_text(l_week, weekday);
    lv_label_set_text(l_time, time_str);
}

lv_obj_t *ui_page2_clock_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_img(s, &background, 0, 0);
    overlay(s);
    ui_img(s, &static_page_2, 0, 0);
    ui_img_size(s, &icon_back, 12, 14, 38, 40);
    ui_img_size(s, &icon_wifi_top, 438, 18, 24, 24);
    ui_img_size(s, &icon_drop, 338, 216, 26, 30);
    i_wx = ui_img_size(s, &icon_wx_partly, 322, 40, 88, 61);
    l_city = ui_label(s, "", 44, 22, 90, &font_ui_18_700, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_date = ui_label(s, "", 44, 76, 140, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_week = ui_label(s, "", 178, 76, 80, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_time = ui_label(s, "", 34, 122, 260, &font_ui_52_800, lv_color_hex(0xF8FBFF), LV_TEXT_ALIGN_LEFT);
    l_wx = ui_label(s, "", 424, 84, 48, &font_ui_16_600, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_temp = ui_label(s, "", 344, 128, 100, &font_ui_36_800, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_feel = ui_label(s, "", 344, 174, 90, &font_ui_16_600, C_TXT, LV_TEXT_ALIGN_LEFT);
    l_hum = ui_label(s, "", 382, 224, 70, &font_ui_26_700, C_TXT, LV_TEXT_ALIGN_LEFT);
    ui_label(s, "湿度", 382, 262, 52, &font_ui_16_600, C_TXT, LV_TEXT_ALIGN_LEFT);
    ui_hotzone(s, 12, 14, 38, 40, ui_back_cb, (void *)(intptr_t)2);
    weather_clock_data_t demo = {"广州市", "2025年5月20日", "星期二", "10:30:45", "多云", WX_PARTLY, 26, 27, 68, 4};
    ui_clock_update(&demo);
    return s;
}
