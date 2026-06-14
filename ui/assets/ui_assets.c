#include "ui_assets.h"
const lv_image_dsc_t *ui_weather_icon(weather_icon_t w) {
    switch (w) {
        case WX_SUNNY:   return &icon_wx_sunny;
        case WX_PARTLY:  return &icon_wx_partly;
        case WX_CLOUDY:  return &icon_wx_cloudy;
        case WX_RAIN:    return &icon_wx_rain;
        case WX_THUNDER: return &icon_wx_thunder;
        case WX_SNOW:    return &icon_wx_snow;
        default:         return &icon_wx_partly;
    }
}

/* 电量分档与 battery.pen 页面11 规范一致：0/10/25/50/75/100 六档。
 * 阈值取相邻档位中点，落入哪一档就显示哪张切图。 */
const lv_image_dsc_t *ui_battery_icon(int percent, int charging) {
    int bucket;
    if (percent <= 5)        bucket = 0;
    else if (percent <= 17)  bucket = 10;
    else if (percent <= 37)  bucket = 25;
    else if (percent <= 62)  bucket = 50;
    else if (percent <= 87)  bucket = 75;
    else                     bucket = 100;

    if (charging) {
        switch (bucket) {
            case 0:   return &bat_0_chg;
            case 10:  return &bat_10_chg;
            case 25:  return &bat_25_chg;
            case 50:  return &bat_50_chg;
            case 75:  return &bat_75_chg;
            default:  return &bat_100_chg;
        }
    }
    switch (bucket) {
        case 0:   return &bat_0;
        case 10:  return &bat_10;
        case 25:  return &bat_25;
        case 50:  return &bat_50;
        case 75:  return &bat_75;
        default:  return &bat_100;
    }
}
