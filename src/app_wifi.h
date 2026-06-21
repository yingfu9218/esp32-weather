#ifndef APP_WIFI_H
#define APP_WIFI_H

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

esp_err_t app_wifi_init(void);
void app_wifi_set_powersave(bool on);   /* on=true 切 MIN_MODEM（息屏省电），false 切回 NONE */
void app_wifi_refresh_ui(void);
void app_wifi_refresh_netinfo_ui(void);
void app_wifi_scan(void);
void app_wifi_select_ap(int index);
void app_wifi_connect_selected(const char *password, bool save);
bool app_wifi_is_connected(void);
bool app_wifi_get_ip(char *buf, size_t buf_size);
// 网络上线/下线时回调（connected=true 表示刚拿到 IP）
void app_wifi_register_observer(void (*cb)(bool connected));

#endif
