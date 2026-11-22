#ifndef UI_DATA_H
#define UI_DATA_H

#include "lvgl.h"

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
    int outdoor_temperature;
    int humidity;
    int wifi_level;
} weather_clock_data_t;
void ui_clock_update(weather_clock_data_t *d);
void ui_clock_sensor_update(int temperature, int humidity);
void ui_clock_weather_update(const char *weather_text, weather_icon_t icon, int outdoor_temperature);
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

// Claude 订阅额度（claudeapi/claudeapi.py）：5 小时 / 每周两档，数据为剩余百分比（0-100）。
// reset_*_at 为 Unix 秒，0 表示未知；valid=0 时页面显示 "--" 占位。
typedef struct {
    int valid;
    int remain_5h_pct;
    int remain_7d_pct;
    long long reset_5h_at;
    long long reset_7d_at;
} claude_usage_t;
void ui_claude_update(const claude_usage_t *d);

// Codex 额度：只有 5 小时 / 每周两档，数据为剩余百分比（0-100）。
// reset_*_at 为 Unix 秒，0 表示未知；valid=0 时页面显示 "--" 占位。
typedef struct {
    int valid;
    int remain_5h_pct;
    int remain_7d_pct;
    long long reset_5h_at;
    long long reset_7d_at;
} codex_usage_t;
void ui_codex_update(const codex_usage_t *d);

// Antigravity 额度（claudeapi/antigravityapi.py）：
// Gemini Models (5h/1w)、Claude & GPT (5h/1w)、Gemini 4 Argon (1w)。
typedef struct {
    int valid;
    int remain_pct;
    long long reset_at;
} agy_bucket_t;

typedef struct {
    int valid;
    agy_bucket_t gemini_5h;
    agy_bucket_t gemini_7d;
    agy_bucket_t claude_5h;
    agy_bucket_t claude_7d;
    agy_bucket_t argon_7d;
} antigravity_usage_t;
void ui_antigravity_update(const antigravity_usage_t *d);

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
    int level;
} volume_t;
void ui_volume_update(volume_t *d);

typedef struct {
    int enabled;       /* 是否开启节能 */
    int battery_only;  /* 仅在电池模式下生效 */
    int minutes;       /* 无操作多少分钟后进入节能（10-60） */
} powersave_t;
void ui_powersave_update(powersave_t *d);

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

typedef enum {
    XIAOZHI_MSG_USER,
    XIAOZHI_MSG_ASSISTANT
} xiaozhi_message_role_t;

typedef enum {
    XIAOZHI_STATE_UNCONFIGURED,
    XIAOZHI_STATE_ACTIVATING,
    XIAOZHI_STATE_CONNECTING,
    XIAOZHI_STATE_IDLE,
    XIAOZHI_STATE_LISTENING,
    XIAOZHI_STATE_THINKING,
    XIAOZHI_STATE_SPEAKING,
} xiaozhi_state_t;

#define XIAOZHI_MESSAGE_MAX 8
#define XIAOZHI_MESSAGE_TEXT_MAX 256
#define XIAOZHI_MESSAGE_TIME_MAX 8

typedef struct {
    xiaozhi_message_role_t role;
    char text[XIAOZHI_MESSAGE_TEXT_MAX];
    char time[XIAOZHI_MESSAGE_TIME_MAX];
    const lv_image_dsc_t *avatar;
} xiaozhi_message_t;

typedef struct {
    const lv_image_dsc_t *user_avatar;
    const lv_image_dsc_t *assistant_avatar;
    char voice_label[24];
    xiaozhi_message_t messages[XIAOZHI_MESSAGE_MAX];
    int message_count;
} xiaozhi_chat_t;
void ui_xiaozhi_update(xiaozhi_chat_t *d);
void ui_xiaozhi_set_state(xiaozhi_state_t state);
void ui_xiaozhi_append_message(xiaozhi_message_role_t role,
                               const char *text, const char *time);
void ui_xiaozhi_update_last_text(const char *text);
void ui_xiaozhi_show_activation(const char *code);
void ui_xiaozhi_set_press_handler(void (*press)(void *user),
                                  void (*release)(void *user), void *user);

/* 电池电量（右上角图标，所有页面共用）。
 * percent: 0-100；charging: 0=未充电, 非0=充电中。*/
void ui_battery_update(int percent, int charging);

#endif
