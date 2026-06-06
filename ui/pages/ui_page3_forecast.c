#include "ui_page3_forecast.h"

#include <stdint.h>

#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_data.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static const int IX[3] = {58, 204, 350};
static const int DX[3] = {62, 208, 354};
static const int date_x[3] = {45, 191, 337};
static const int day_x[3] = {98, 244, 390};
static const int wx_x[3] = {78, 224, 370};
static const int temp_x[3] = {55, 201, 347};
static const int hum_x[3] = {90, 236, 382};
static lv_obj_t *i_wx[3], *l_date[3], *l_day[3], *l_wx[3], *l_temp[3], *l_hum[3];

void ui_forecast_update(forecast_data_t *d) {
    for (int i = 0; i < 3; i++) {
        forecast_day_t *x = &d->day[i];
        lv_image_set_src(i_wx[i], ui_weather_icon(x->icon));
        lv_label_set_text(l_date[i], x->date);
        lv_label_set_text(l_day[i], x->dayname);
        lv_label_set_text(l_wx[i], x->weather);
        lv_label_set_text(l_temp[i], x->temp_range);
        lv_label_set_text(l_hum[i], x->humidity);
    }
}

lv_obj_t *ui_page3_forecast_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_panel(s, 22, 66, 141, 236, 16, C_PANEL, C_BORDER, 1);
    ui_panel(s, 176, 66, 134, 236, 16, C_PANEL, C_BORDER, 1);
    ui_panel(s, 320, 66, 141, 236, 16, C_PANEL, C_BORDER, 1);
    ui_img_size(s, &icon_back, 16, 14, 38, 40);
    ui_img_size(s, &icon_refresh, 438, 16, 28, 28);
    ui_label(s, "3天天气预报", 180, 24, 130, &font_ui_18_800, C_TXT, LV_TEXT_ALIGN_CENTER);
    for (int i = 0; i < 3; i++) {
        i_wx[i] = ui_img_size(s, &icon_wx_partly, IX[i], 116, 62, 43);
        ui_img_size(s, &icon_drop, DX[i], 232, 24, 28);
        l_date[i] = ui_label(s, "", date_x[i], 90, 50, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
        l_day[i] = ui_label(s, "", day_x[i], 90, 50, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
        l_wx[i] = ui_label(s, "", wx_x[i], 166, 60, &font_ui_16_600, C_TXT, LV_TEXT_ALIGN_LEFT);
        l_temp[i] = ui_label(s, "", temp_x[i], 206, 100, &font_ui_16_500, C_TXT, LV_TEXT_ALIGN_LEFT);
        l_hum[i] = ui_label(s, "", hum_x[i], 240, 60, &font_ui_20_600, C_TXT, LV_TEXT_ALIGN_LEFT);
    }
    ui_hotzone(s, 16, 14, 38, 40, ui_back_cb, (void *)(intptr_t)3);
    forecast_data_t demo = {{{"05/20", "今天", "多云", WX_PARTLY, "26°C / 21°C", "68%"},
                             {"05/21", "明天", "小雨", WX_RAIN, "24°C / 20°C", "72%"},
                             {"05/22", "后天", "阴", WX_CLOUDY, "23°C / 19°C", "65%"}}};
    ui_forecast_update(&demo);
    return s;
}
