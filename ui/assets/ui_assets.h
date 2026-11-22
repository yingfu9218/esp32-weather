#ifndef UI_ASSETS_H
#define UI_ASSETS_H
#include "lvgl.h"
#include "../ui_data.h"   /* weather_icon_t (created in a later task) */

LV_IMAGE_DECLARE(background);
LV_IMAGE_DECLARE(static_page_1); LV_IMAGE_DECLARE(static_page_2);
LV_IMAGE_DECLARE(static_page_4); LV_IMAGE_DECLARE(static_page_5);
LV_IMAGE_DECLARE(static_page_9); LV_IMAGE_DECLARE(static_page_10);
LV_IMAGE_DECLARE(icon_back); LV_IMAGE_DECLARE(icon_refresh);
LV_IMAGE_DECLARE(icon_location); LV_IMAGE_DECLARE(icon_drop);
LV_IMAGE_DECLARE(icon_calendar); LV_IMAGE_DECLARE(icon_clock_blue);
LV_IMAGE_DECLARE(icon_eye_off); LV_IMAGE_DECLARE(icon_lock);
LV_IMAGE_DECLARE(icon_signal); LV_IMAGE_DECLARE(icon_sun_high);
LV_IMAGE_DECLARE(icon_sun_low); LV_IMAGE_DECLARE(icon_claude_logo);
LV_IMAGE_DECLARE(icon_wifi_top); LV_IMAGE_DECLARE(icon_wifi_big);
LV_IMAGE_DECLARE(icon_wifi_small); LV_IMAGE_DECLARE(icon_wifi_connected);
LV_IMAGE_DECLARE(icon_menu_clock); LV_IMAGE_DECLARE(icon_menu_forecast);
LV_IMAGE_DECLARE(icon_menu_claude); LV_IMAGE_DECLARE(icon_menu_codex);
LV_IMAGE_DECLARE(icon_codex_logo); LV_IMAGE_DECLARE(icon_menu_antigravity);
LV_IMAGE_DECLARE(icon_antigravity_logo); LV_IMAGE_DECLARE(icon_menu_settings);
LV_IMAGE_DECLARE(icon_menu_host); LV_IMAGE_DECLARE(icon_settings_wifi);
LV_IMAGE_DECLARE(icon_settings_sun); LV_IMAGE_DECLARE(icon_settings_info);
LV_IMAGE_DECLARE(icon_settings_network); LV_IMAGE_DECLARE(icon_settings_service);
LV_IMAGE_DECLARE(icon_wx_sunny); LV_IMAGE_DECLARE(icon_wx_partly);
LV_IMAGE_DECLARE(icon_wx_cloudy); LV_IMAGE_DECLARE(icon_wx_rain);
LV_IMAGE_DECLARE(icon_wx_thunder); LV_IMAGE_DECLARE(icon_wx_snow);
LV_IMAGE_DECLARE(xiaozhi_bg_decor); LV_IMAGE_DECLARE(xiaozhi_mic_voice);
LV_IMAGE_DECLARE(xiaozhi_user_avatar); LV_IMAGE_DECLARE(xiaozhi_robot_avatar);

/* 电池电量状态切图（battery.pen 页面11 导出，6 档 x 充电/非充电） */
LV_IMAGE_DECLARE(bat_0);   LV_IMAGE_DECLARE(bat_10);   LV_IMAGE_DECLARE(bat_25);
LV_IMAGE_DECLARE(bat_50);  LV_IMAGE_DECLARE(bat_75);   LV_IMAGE_DECLARE(bat_100);
LV_IMAGE_DECLARE(bat_0_chg);  LV_IMAGE_DECLARE(bat_10_chg);  LV_IMAGE_DECLARE(bat_25_chg);
LV_IMAGE_DECLARE(bat_50_chg); LV_IMAGE_DECLARE(bat_75_chg);  LV_IMAGE_DECLARE(bat_100_chg);

const lv_image_dsc_t *ui_weather_icon(weather_icon_t w);
/* 按电量百分比(0-100)与是否充电，返回对应的电池切图 */
const lv_image_dsc_t *ui_battery_icon(int percent, int charging);
#endif
