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
