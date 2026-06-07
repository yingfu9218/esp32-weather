#ifndef UI_DATA_H
#define UI_DATA_H

typedef enum {
    WX_SUNNY,
    WX_PARTLY,
    WX_CLOUDY,
    WX_RAIN,
    WX_THUNDER,
    WX_SNOW
} weather_icon_t;

typedef struct {
    char city[32];
    char date[24];
    char weekday[12];
    char time_str[12];
    char weather[16];
    weather_icon_t icon;
    int temperature;
    int feels_like;
    int humidity;
    int wifi_level;
} weather_clock_data_t;
void ui_clock_update(weather_clock_data_t *d);
void ui_clock_sensor_update(int temperature, int humidity);
void ui_clock_weather_update(const char *weather_text, weather_icon_t icon);
void ui_clock_time_update(const char *date, const char *weekday, const char *time_str);

typedef struct {
    char date[12];
    char dayname[12];
    char weather[16];
    weather_icon_t icon;
    char temp_range[16];
    char humidity[8];
} forecast_day_t;
typedef struct {
    forecast_day_t day[3];
} forecast_data_t;
void ui_forecast_update(forecast_data_t *d);

typedef struct {
    char update_time[32];
    char daily_label[32];
    char daily_cost[24];
    int daily_pct;
    char model_name[32];
    char model_cost[24];
    int model_pct;
    char remain_hours[16];
    int remain_hours_pct;
    char remain_week[16];
    char remain_week_date[24];
    int remain_week_pct;
} claude_usage_t;
void ui_claude_update(claude_usage_t *d);
void ui_claude_usage_update(const char *daily_cost, int daily_pct,
                            const char *week_cost, int week_pct,
                            int window_pct, const char *week_date);

typedef struct {
    char ssid[33];
    int locked;
    int signal;
} wifi_ap_t;
#define WIFI_AP_LIST_MAX 16
typedef struct {
    char ssid[33];
    char ip[16];
    int locked;
    int signal;
    wifi_ap_t list[WIFI_AP_LIST_MAX];
    int list_count;
} wifi_settings_t;
void ui_wifi_update(wifi_settings_t *d);

typedef struct {
    char ssid[33];
    char enc_type[24];
    char password[64];
    int show_password;
    int save_password;
} wifi_connect_t;
void ui_wifi_connect_update(wifi_connect_t *d);
void ui_wifi_connect_status_set(const char *status);

typedef struct {
    int level;
    int auto_brightness;
} brightness_t;
void ui_brightness_update(brightness_t *d);

typedef struct {
    int cpu_pct;
    char cpu_sub[24];
    int mem_pct;
    char mem_sub[24];
    int disk_pct;
    char disk_sub[24];
    char up_speed[16];
    char down_speed[16];
    char uptime[64];
} host_monitor_t;
void ui_host_update(host_monitor_t *d);

typedef struct {
    char wifi_name[33];
    char ip[16];
    char gateway[16];
    char netmask[16];
    char dns[16];
} netinfo_t;
void ui_netinfo_update(netinfo_t *d);

#endif
