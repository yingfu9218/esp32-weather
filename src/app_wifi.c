#include "app_wifi.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_types.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl_port.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "ui.h"
#include "ui_data.h"

#define APP_WIFI_SCAN_MAX 16
#define APP_WIFI_UI_MAX WIFI_AP_LIST_MAX
#define APP_WIFI_RETRY_MAX 2
#define APP_WIFI_RECONNECT_PERIOD_MS 10000
#define APP_WIFI_NVS_NAMESPACE "wifi_cfg"
#define APP_WIFI_NVS_SSID "ssid"
#define APP_WIFI_NVS_PASSWORD "password"

static const char *TAG = "app_wifi";

static SemaphoreHandle_t s_lock;
static esp_netif_t *s_sta_netif;
static bool s_initialized;
static bool s_connected;
static bool s_connecting;
static bool s_scanning;
static bool s_manual_disconnect;
static bool s_pending_save;
static bool s_user_connect;
static bool s_reconnect_pending;
static int s_retry_count;
static int s_ap_count;
static int s_selected_index = -1;
static wifi_ap_record_t s_ap[APP_WIFI_UI_MAX];
static wifi_ap_record_t s_scan_records[APP_WIFI_SCAN_MAX];
static wifi_auth_mode_t s_selected_auth = WIFI_AUTH_OPEN;
static bool s_nav_wifi_page_pending;
static char s_connected_ssid[33];
static char s_ip[16];
static char s_gateway[16];
static char s_netmask[16];
static char s_dns[16];
static char s_target_ssid[33];
static char s_target_password[64];
static char s_connect_status[16];
static TaskHandle_t s_reconnect_task;

static esp_err_t start_connect(const char *ssid, const char *password, bool save, bool user_connect);

static void state_lock(void)
{
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void state_unlock(void)
{
    if (s_lock) xSemaphoreGive(s_lock);
}

#define WIFI_MAX_OBSERVERS 4
static void (*s_net_observers[WIFI_MAX_OBSERVERS])(bool);
static int s_net_observer_count;

static void notify_net_observers(bool connected)
{
    ESP_LOGI(TAG, "notify net observers: connected=%d count=%d", connected ? 1 : 0, s_net_observer_count);
    for (int i = 0; i < s_net_observer_count; i++) {
        if (s_net_observers[i]) s_net_observers[i](connected);
    }
}

static void copy_cstr(char *dst, size_t dst_size, const char *src)
{
    if (!dst || dst_size == 0) return;
    if (!src) src = "";
    strlcpy(dst, src, dst_size);
}

static int rssi_to_signal(int8_t rssi)
{
    if (rssi >= -55) return 4;
    if (rssi >= -67) return 3;
    if (rssi >= -80) return 2;
    return 1;
}

static bool auth_is_open(wifi_auth_mode_t auth)
{
    return auth == WIFI_AUTH_OPEN;
}

static const char *auth_label(wifi_auth_mode_t auth)
{
    switch (auth) {
    case WIFI_AUTH_OPEN:
        return "OPEN";
    case WIFI_AUTH_WEP:
        return "WEP";
    case WIFI_AUTH_WPA_PSK:
        return "WPA";
    case WIFI_AUTH_WPA2_PSK:
        return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:
        return "WPA/WPA2";
    case WIFI_AUTH_WPA2_WPA3_PSK:
        return "WPA2/WPA3";
    case WIFI_AUTH_WPA3_PSK:
        return "WPA3";
    default:
        return "加密网络";
    }
}

static bool is_password_reason(uint8_t reason)
{
    return reason == WIFI_REASON_AUTH_FAIL ||
           reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
           reason == WIFI_REASON_HANDSHAKE_TIMEOUT;
}

static void save_credentials(const char *ssid, const char *password)
{
    nvs_handle_t nvs = 0;
    esp_err_t err = nvs_open(APP_WIFI_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open NVS failed: %s", esp_err_to_name(err));
        return;
    }

    err = nvs_set_str(nvs, APP_WIFI_NVS_SSID, ssid ? ssid : "");
    if (err == ESP_OK) err = nvs_set_str(nvs, APP_WIFI_NVS_PASSWORD, password ? password : "");
    if (err == ESP_OK) err = nvs_commit(nvs);
    if (err != ESP_OK) ESP_LOGE(TAG, "save credentials failed: %s", esp_err_to_name(err));
    nvs_close(nvs);
}

static bool load_credentials(char *ssid, size_t ssid_size, char *password, size_t password_size)
{
    nvs_handle_t nvs = 0;
    esp_err_t err = nvs_open(APP_WIFI_NVS_NAMESPACE, NVS_READONLY, &nvs);
    if (err != ESP_OK) return false;

    size_t ssid_len = ssid_size;
    size_t password_len = password_size;
    err = nvs_get_str(nvs, APP_WIFI_NVS_SSID, ssid, &ssid_len);
    if (err == ESP_OK) {
        esp_err_t pw_err = nvs_get_str(nvs, APP_WIFI_NVS_PASSWORD, password, &password_len);
        if (pw_err == ESP_ERR_NVS_NOT_FOUND) {
            password[0] = '\0';
        } else if (pw_err != ESP_OK) {
            err = pw_err;
        }
    }
    nvs_close(nvs);
    return err == ESP_OK && ssid[0] != '\0';
}

static void schedule_saved_reconnect(void)
{
    state_lock();
    s_reconnect_pending = true;
    TaskHandle_t task = s_reconnect_task;
    state_unlock();

    ESP_LOGI(TAG, "schedule saved WiFi reconnect");
    if (task) xTaskNotifyGive(task);
}

static void reconnect_task(void *arg)
{
    (void)arg;
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        while (1) {
            bool should_reconnect;

            state_lock();
            should_reconnect = s_reconnect_pending && !s_connected && !s_connecting;
            state_unlock();
            if (!should_reconnect) break;

            char ssid[33] = {0};
            char password[64] = {0};
            if (!load_credentials(ssid, sizeof(ssid), password, sizeof(password))) {
                ESP_LOGW(TAG, "no saved WiFi credentials, stop reconnect");
                state_lock();
                s_reconnect_pending = false;
                state_unlock();
                break;
            }

            ESP_LOGI(TAG, "reconnect saved WiFi: %s", ssid);
            start_connect(ssid, password, false, false);
            // 固定退避：连上后 ip/disconnect 会把 pending 清掉，下一轮自然退出；
            // 若 AP 仍不在，间隔 10s 再试，避免 retry 耗尽后被立即唤醒狂连发热。
            vTaskDelay(pdMS_TO_TICKS(APP_WIFI_RECONNECT_PERIOD_MS));
        }
    }
}

static void build_wifi_settings(wifi_settings_t *settings)
{
    memset(settings, 0, sizeof(*settings));
    copy_cstr(settings->ssid, sizeof(settings->ssid), s_connected ? s_connected_ssid : "暂无连接");
    copy_cstr(settings->ip, sizeof(settings->ip), s_connected ? s_ip : "0.0.0.0");
    settings->locked = s_connected && s_target_password[0] != '\0';
    settings->signal = 0;
    if (s_connected) {
        for (int i = 0; i < s_ap_count; i++) {
            if (strncmp(s_connected_ssid, (const char *)s_ap[i].ssid, sizeof(s_connected_ssid)) == 0) {
                settings->signal = rssi_to_signal(s_ap[i].rssi);
                break;
            }
        }
    }

    if (s_scanning) {
        settings->list_count = 1;
        copy_cstr(settings->list[0].ssid, sizeof(settings->list[0].ssid), "扫描中...");
        return;
    }

    if (s_ap_count == 0) {
        settings->list_count = 1;
        copy_cstr(settings->list[0].ssid, sizeof(settings->list[0].ssid), "未发现网络");
        return;
    }

    settings->list_count = s_ap_count;
    for (int i = 0; i < s_ap_count; i++) {
        copy_cstr(settings->list[i].ssid, sizeof(settings->list[i].ssid), (const char *)s_ap[i].ssid);
        settings->list[i].locked = !auth_is_open(s_ap[i].authmode);
        settings->list[i].signal = rssi_to_signal(s_ap[i].rssi);
    }
}

static void build_netinfo(netinfo_t *netinfo)
{
    memset(netinfo, 0, sizeof(*netinfo));
    copy_cstr(netinfo->wifi_name, sizeof(netinfo->wifi_name), s_connected ? s_connected_ssid : "暂无连接");
    copy_cstr(netinfo->ip, sizeof(netinfo->ip), s_connected ? s_ip : "0.0.0.0");
    copy_cstr(netinfo->gateway, sizeof(netinfo->gateway), s_connected ? s_gateway : "0.0.0.0");
    copy_cstr(netinfo->netmask, sizeof(netinfo->netmask), s_connected ? s_netmask : "0.0.0.0");
    copy_cstr(netinfo->dns, sizeof(netinfo->dns), s_connected ? s_dns : "0.0.0.0");
}

static void wifi_page_async_cb(void *user_data)
{
    (void)user_data;
    wifi_settings_t settings;
    bool nav_wifi;

    state_lock();
    build_wifi_settings(&settings);
    nav_wifi = s_nav_wifi_page_pending;
    s_nav_wifi_page_pending = false;
    state_unlock();

    ui_wifi_update(&settings);
    if (nav_wifi) ui_nav_to(6);
}

static void push_wifi_page(bool nav_wifi)
{
    state_lock();
    if (nav_wifi) s_nav_wifi_page_pending = true;
    state_unlock();

    lvgl_port_lock();
    lv_async_call(wifi_page_async_cb, NULL);
    lvgl_port_unlock();
}

static void netinfo_async_cb(void *user_data)
{
    (void)user_data;
    netinfo_t netinfo;

    state_lock();
    build_netinfo(&netinfo);
    state_unlock();

    ui_netinfo_update(&netinfo);
}

static void push_netinfo_page(void)
{
    lvgl_port_lock();
    lv_async_call(netinfo_async_cb, NULL);
    lvgl_port_unlock();
}

static void connect_status_async_cb(void *user_data)
{
    (void)user_data;
    char status[16];

    state_lock();
    copy_cstr(status, sizeof(status), s_connect_status);
    state_unlock();

    ui_wifi_connect_status_set(status);
}

static void push_connect_status(const char *status)
{
    state_lock();
    copy_cstr(s_connect_status, sizeof(s_connect_status), status ? status : "连接");
    state_unlock();

    lvgl_port_lock();
    lv_async_call(connect_status_async_cb, NULL);
    lvgl_port_unlock();
}

static void show_selected_page(const char *ssid, wifi_auth_mode_t auth)
{
    wifi_connect_t data;
    memset(&data, 0, sizeof(data));
    copy_cstr(data.ssid, sizeof(data.ssid), ssid);
    copy_cstr(data.enc_type, sizeof(data.enc_type), auth_label(auth));
    data.show_password = 0;
    data.save_password = 1;

    lvgl_port_lock();
    ui_wifi_connect_update(&data);
    ui_wifi_connect_status_set("连接");
    ui_nav_to(7);
    lvgl_port_unlock();
}

static esp_err_t start_connect(const char *ssid, const char *password, bool save, bool user_connect)
{
    wifi_config_t config;
    memset(&config, 0, sizeof(config));
    copy_cstr((char *)config.sta.ssid, sizeof(config.sta.ssid), ssid);
    copy_cstr((char *)config.sta.password, sizeof(config.sta.password), password);

    bool was_connected;
    state_lock();
    was_connected = s_connected;
    copy_cstr(s_target_ssid, sizeof(s_target_ssid), ssid);
    copy_cstr(s_target_password, sizeof(s_target_password), password);
    s_connecting = true;
    s_pending_save = save;
    s_user_connect = user_connect;
    s_retry_count = 0;
    s_manual_disconnect = false;
    if (user_connect) s_reconnect_pending = false;
    state_unlock();

    esp_err_t err = esp_wifi_disconnect();
    if (err == ESP_OK && was_connected) {
        state_lock();
        s_manual_disconnect = true;
        state_unlock();
    } else if (err != ESP_ERR_WIFI_NOT_CONNECT) {
        ESP_LOGW(TAG, "disconnect before connect: %s", esp_err_to_name(err));
    }

    err = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (err == ESP_OK) err = esp_wifi_connect();
    if (err != ESP_OK) {
        state_lock();
        s_connecting = false;
        s_pending_save = false;
        s_user_connect = false;
        s_manual_disconnect = false;
        state_unlock();
        ESP_LOGE(TAG, "connect failed: %s", esp_err_to_name(err));
        if (user_connect) push_connect_status("连接失败");
    } else if (user_connect) {
        push_connect_status("正在连接");
    }
    push_wifi_page(false);
    return err;
}

static void sort_records_by_rssi(wifi_ap_record_t *records, uint16_t count)
{
    for (uint16_t i = 0; i < count; i++) {
        for (uint16_t j = i + 1; j < count; j++) {
            if (records[j].rssi > records[i].rssi) {
                wifi_ap_record_t tmp = records[i];
                records[i] = records[j];
                records[j] = tmp;
            }
        }
    }
}

static bool ssid_already_kept(const wifi_ap_record_t *records, int count, const uint8_t *ssid)
{
    for (int i = 0; i < count; i++) {
        if (strncmp((const char *)records[i].ssid, (const char *)ssid, sizeof(records[i].ssid)) == 0) {
            return true;
        }
    }
    return false;
}

static void handle_scan_done(void)
{
    uint16_t ap_num = 0;
    memset(s_scan_records, 0, sizeof(s_scan_records));

    esp_err_t err = esp_wifi_scan_get_ap_num(&ap_num);
    if (err == ESP_OK && ap_num > APP_WIFI_SCAN_MAX) ap_num = APP_WIFI_SCAN_MAX;
    if (err == ESP_OK && ap_num > 0) err = esp_wifi_scan_get_ap_records(&ap_num, s_scan_records);

    state_lock();
    s_scanning = false;
    s_selected_index = -1;
    s_selected_auth = WIFI_AUTH_OPEN;
    s_ap_count = 0;
    if (err == ESP_OK) {
        sort_records_by_rssi(s_scan_records, ap_num);
        for (uint16_t i = 0; i < ap_num && s_ap_count < APP_WIFI_UI_MAX; i++) {
            if (s_scan_records[i].ssid[0] == '\0') continue;
            if (ssid_already_kept(s_ap, s_ap_count, s_scan_records[i].ssid)) continue;
            s_ap[s_ap_count++] = s_scan_records[i];
        }
    } else {
        ESP_LOGE(TAG, "read scan results failed: %s", esp_err_to_name(err));
    }
    state_unlock();

    push_wifi_page(false);
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_base;

    if (event_id == WIFI_EVENT_SCAN_DONE) {
        handle_scan_done();
        return;
    }

    if (event_id != WIFI_EVENT_STA_DISCONNECTED) return;

    wifi_event_sta_disconnected_t *disc = (wifi_event_sta_disconnected_t *)event_data;
    ESP_LOGW(TAG, "STA disconnected: reason=%u", (unsigned)disc->reason);
    bool reconnect = false;
    bool user_connect = false;
    bool password_error = false;
    bool ignored_manual = false;
    bool saved_reconnect = false;

    state_lock();
    if (s_manual_disconnect) {
        s_manual_disconnect = false;
        ignored_manual = true;
    } else {
        user_connect = s_user_connect;
        password_error = user_connect && is_password_reason(disc->reason);
        s_connected = false;
        s_connected_ssid[0] = '\0';
        copy_cstr(s_ip, sizeof(s_ip), "0.0.0.0");
        copy_cstr(s_gateway, sizeof(s_gateway), "0.0.0.0");
        copy_cstr(s_netmask, sizeof(s_netmask), "0.0.0.0");
        copy_cstr(s_dns, sizeof(s_dns), "0.0.0.0");

        if (s_connecting && !password_error && s_retry_count < APP_WIFI_RETRY_MAX) {
            reconnect = true;
            s_retry_count++;
        } else {
            s_connecting = false;
            s_pending_save = false;
            s_user_connect = false;
            saved_reconnect = !password_error;
        }
    }
    state_unlock();

    if (ignored_manual) return;
    notify_net_observers(false);
    if (reconnect) {
        esp_wifi_connect();
    } else if (user_connect) {
        push_connect_status(password_error ? "密码错误" : "连接失败");
    }
    if (saved_reconnect) {
        schedule_saved_reconnect();
    }
    push_wifi_page(false);
    push_netinfo_page();
}

static void ip_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_base;
    if (event_id != IP_EVENT_STA_GOT_IP) return;

    ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
    esp_netif_dns_info_t dns_info;
    char dns[16] = "0.0.0.0";
    char ssid[33];
    char password[64];
    bool should_save = false;
    bool user_connect = false;

    if (s_sta_netif && esp_netif_get_dns_info(s_sta_netif, ESP_NETIF_DNS_MAIN, &dns_info) == ESP_OK) {
        esp_ip4addr_ntoa(&dns_info.ip.u_addr.ip4, dns, sizeof(dns));
    }

    state_lock();
    s_connected = true;
    s_connecting = false;
    s_reconnect_pending = false;
    s_retry_count = 0;
    copy_cstr(s_connected_ssid, sizeof(s_connected_ssid), s_target_ssid);
    esp_ip4addr_ntoa(&event->ip_info.ip, s_ip, sizeof(s_ip));
    esp_ip4addr_ntoa(&event->ip_info.gw, s_gateway, sizeof(s_gateway));
    esp_ip4addr_ntoa(&event->ip_info.netmask, s_netmask, sizeof(s_netmask));
    copy_cstr(s_dns, sizeof(s_dns), dns);
    should_save = s_pending_save;
    user_connect = s_user_connect;
    copy_cstr(ssid, sizeof(ssid), s_target_ssid);
    copy_cstr(password, sizeof(password), s_target_password);
    s_pending_save = false;
    s_user_connect = false;
    state_unlock();
    if (s_reconnect_task) xTaskNotifyGive(s_reconnect_task);

    if (should_save) save_credentials(ssid, password);

    if (user_connect) {
        push_connect_status("连接成功");
        push_wifi_page(true);
    } else {
        push_wifi_page(false);
    }
    push_netinfo_page();

    state_lock();
    bool need_scan = s_ap_count == 0 && !s_scanning;
    state_unlock();
    if (need_scan) app_wifi_scan();

    notify_net_observers(true);
}

void app_wifi_set_powersave(bool on)
{
    /* 息屏切 MAX_MODEM：按 listen_interval 而非每个 DTIM 醒来听 beacon，RF 醒的
     * 次数比 MIN_MODEM 再少一截。收包时延变差没有关系——息屏时小智 ws 已断开、
     * 各 HTTP 轮询已暂停，没有任何服务在等入站数据。唤醒切回 NONE 保证吞吐。
     * connected 态可直接切（IDF 下一个 DTIM 生效）。失败幂等：保持原 PS，不阻塞
     * 节能流程；掉线由 reconnect_task 兜底。*/
    wifi_ps_type_t ps = on ? WIFI_PS_MAX_MODEM : WIFI_PS_NONE;
    esp_err_t err = esp_wifi_set_ps(ps);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "set_ps(%d) failed: %s", on ? 1 : 0, esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "wifi ps -> %s", on ? "MIN_MODEM" : "NONE");
}

esp_err_t app_wifi_init(void)
{
    if (s_initialized) return ESP_OK;

    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock != NULL, ESP_ERR_NO_MEM, TAG, "state mutex create failed");
    BaseType_t task_ret = xTaskCreate(reconnect_task, "wifi_reconnect", 3072, NULL, 2,
                                      &s_reconnect_task);
    ESP_RETURN_ON_FALSE(task_ret == pdPASS, ESP_ERR_NO_MEM, TAG, "reconnect task create failed");

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), TAG, "NVS erase failed");
        err = nvs_flash_init();
    }
    if (err == ESP_ERR_INVALID_STATE) err = ESP_OK;
    ESP_RETURN_ON_ERROR(err, TAG, "NVS init failed");
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init failed");
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_RETURN_ON_ERROR(err, TAG, "event loop init failed");
    }

    s_sta_netif = esp_netif_create_default_wifi_sta();
    ESP_RETURN_ON_FALSE(s_sta_netif != NULL, ESP_FAIL, TAG, "create STA netif failed");

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&cfg), TAG, "WiFi init failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                            wifi_event_handler, NULL, NULL),
                        TAG, "WiFi event register failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                            ip_event_handler, NULL, NULL),
                        TAG, "IP event register failed");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "WiFi storage failed");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "WiFi mode failed");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "WiFi start failed");
    // 关闭 modem-sleep：默认 WIFI_PS_MIN_MODEM 在 CPU/外设负载变重后
    // 容易错过 beacon 触发 reason=200 BEACON_TIMEOUT 掉线。STA 常驻在线场景关掉更稳。
    esp_err_t ps_err = esp_wifi_set_ps(WIFI_PS_NONE);
    if (ps_err != ESP_OK) {
        ESP_LOGW(TAG, "set ps none failed: %s", esp_err_to_name(ps_err));
    }

    state_lock();
    copy_cstr(s_ip, sizeof(s_ip), "0.0.0.0");
    copy_cstr(s_gateway, sizeof(s_gateway), "0.0.0.0");
    copy_cstr(s_netmask, sizeof(s_netmask), "0.0.0.0");
    copy_cstr(s_dns, sizeof(s_dns), "0.0.0.0");
    s_initialized = true;
    state_unlock();

    push_wifi_page(false);
    push_netinfo_page();

    char ssid[33] = {0};
    char password[64] = {0};
    if (load_credentials(ssid, sizeof(ssid), password, sizeof(password))) {
        ESP_LOGI(TAG, "auto connecting saved WiFi: %s", ssid);
        start_connect(ssid, password, false, false);
    } else {
        app_wifi_scan();
    }
    return ESP_OK;
}

void app_wifi_refresh_ui(void)
{
    if (!s_initialized) return;
    push_wifi_page(false);
}

void app_wifi_refresh_netinfo_ui(void)
{
    if (!s_initialized) return;
    push_netinfo_page();
}

bool app_wifi_is_connected(void)
{
    bool c;
    state_lock();
    c = s_connected;
    state_unlock();
    return c;
}

bool app_wifi_get_ip(char *buf, size_t buf_size)
{
    bool ok;
    if (!buf || buf_size == 0) return false;

    state_lock();
    ok = s_connected && s_ip[0] != '\0' && strcmp(s_ip, "0.0.0.0") != 0;
    copy_cstr(buf, buf_size, ok ? s_ip : "");
    state_unlock();
    return ok;
}

void app_wifi_register_observer(void (*cb)(bool connected))
{
    bool call_now = false;
    if (cb && s_net_observer_count < WIFI_MAX_OBSERVERS) {
        s_net_observers[s_net_observer_count++] = cb;
        state_lock();
        call_now = s_connected;
        state_unlock();
        ESP_LOGI(TAG, "registered net observer: count=%d connected=%d",
                 s_net_observer_count, call_now ? 1 : 0);
    } else if (cb) {
        ESP_LOGW(TAG, "net observer list full");
    }
    if (call_now) {
        cb(true);
    }
}

void app_wifi_scan(void)
{
    if (!s_initialized) return;

    state_lock();
    if (s_scanning) {
        state_unlock();
        return;
    }
    s_scanning = true;
    state_unlock();
    push_wifi_page(false);

    wifi_scan_config_t scan_config;
    memset(&scan_config, 0, sizeof(scan_config));
    scan_config.show_hidden = false;
    esp_err_t err = esp_wifi_scan_start(&scan_config, false);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "scan start failed: %s", esp_err_to_name(err));
        state_lock();
        s_scanning = false;
        state_unlock();
        push_wifi_page(false);
    }
}

void app_wifi_select_ap(int index)
{
    char ssid[33];
    wifi_auth_mode_t auth = WIFI_AUTH_OPEN;

    state_lock();
    if (!s_initialized || index < 0 || index >= s_ap_count) {
        state_unlock();
        return;
    }
    s_selected_index = index;
    s_selected_auth = s_ap[index].authmode;
    auth = s_selected_auth;
    copy_cstr(ssid, sizeof(ssid), (const char *)s_ap[index].ssid);
    state_unlock();

    if (auth_is_open(auth)) {
        app_wifi_connect_selected("", true);
    } else {
        show_selected_page(ssid, auth);
    }
}

void app_wifi_connect_selected(const char *password, bool save)
{
    char ssid[33];
    wifi_auth_mode_t auth;

    state_lock();
    if (!s_initialized || s_selected_index < 0 || s_selected_index >= s_ap_count) {
        state_unlock();
        push_connect_status("连接失败");
        return;
    }
    auth = s_selected_auth;
    copy_cstr(ssid, sizeof(ssid), (const char *)s_ap[s_selected_index].ssid);
    state_unlock();

    bool should_save = save || auth_is_open(auth);
    start_connect(ssid, password ? password : "", should_save, true);
}
