#include "app_host_monitor.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "app_config.h"
#include "app_host_monitor_format.h"
#include "app_http.h"
#include "app_wifi.h"
#include "ui.h"
#include "ui_data.h"

#define HTTP_BUF 2048
#define POLL_MS 5000   /* 放宽轮询：2s 太密，TLS/堆压力大且占 RF，5s 已足够实时 */
#define HOST_MONITOR_STACK 4096

static const char *TAG = "app_host_monitor";
static TaskHandle_t s_task;
static volatile bool s_active;
static volatile bool s_refresh_once;
static SemaphoreHandle_t s_cfg_lock;
static app_config_t s_cfg;
static host_monitor_t s_latest;

static void host_async_cb(void *arg)
{
    (void)arg;
    ui_host_update(&s_latest);
}

static double jnum(const cJSON *o, const char *k)
{
    const cJSON *it = cJSON_GetObjectItem(o, k);
    return (it && cJSON_IsNumber(it)) ? it->valuedouble : 0.0;
}

static uint64_t juint64(const cJSON *o, const char *k)
{
    double v = jnum(o, k);
    return v > 0.0 ? (uint64_t)v : 0;
}

static bool parse_metrics(const char *json, host_monitor_t *out)
{
    if (!json || !out) return false;

    cJSON *root = cJSON_Parse(json);
    const cJSON *cpu = root ? cJSON_GetObjectItem(root, "cpu") : NULL;
    const cJSON *memory = root ? cJSON_GetObjectItem(root, "memory") : NULL;
    const cJSON *disk = root ? cJSON_GetObjectItem(root, "disk") : NULL;
    const cJSON *network = root ? cJSON_GetObjectItem(root, "network") : NULL;
    if (!cJSON_IsObject(cpu) || !cJSON_IsObject(memory) ||
        !cJSON_IsObject(disk) || !cJSON_IsObject(network)) {
        ESP_LOGW(TAG, "host metrics json missing required objects");
        cJSON_Delete(root);
        return false;
    }

    memset(out, 0, sizeof(*out));
    out->cpu_pct = host_monitor_pct(jnum(cpu, "percent"));
    out->mem_pct = host_monitor_pct(jnum(memory, "percent"));
    out->disk_pct = host_monitor_pct(jnum(disk, "percent"));
    host_monitor_format_ghz(out->cpu_sub, sizeof(out->cpu_sub), jnum(cpu, "ghz"));
    host_monitor_format_gb(out->mem_sub, sizeof(out->mem_sub),
                           juint64(memory, "used_bytes"),
                           juint64(memory, "total_bytes"));
    host_monitor_format_disk_free(out->disk_sub, sizeof(out->disk_sub),
                                  juint64(disk, "used_bytes"),
                                  juint64(disk, "total_bytes"));
    host_monitor_format_mbps(out->up_speed, sizeof(out->up_speed), "↑", jnum(network, "up_mbps"));
    host_monitor_format_mbps(out->down_speed, sizeof(out->down_speed), "↓", jnum(network, "down_mbps"));
    host_monitor_format_uptime(out->uptime, sizeof(out->uptime),
                               juint64(root, "uptime_seconds"));

    cJSON_Delete(root);
    return true;
}

static void config_snapshot_refresh(void)
{
    app_config_t cfg;
    if (app_config_load(&cfg) != ESP_OK) {
        ESP_LOGW(TAG, "load host monitor config failed");
        memset(&cfg, 0, sizeof(cfg));
    }

    if (s_cfg_lock) xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    s_cfg = cfg;
    if (s_cfg_lock) xSemaphoreGive(s_cfg_lock);
}

static void config_snapshot_copy(app_config_t *out)
{
    if (!out) return;
    if (s_cfg_lock) xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    *out = s_cfg;
    if (s_cfg_lock) xSemaphoreGive(s_cfg_lock);
}

static bool do_refresh(void)
{
    if (!app_wifi_is_connected()) {
        ESP_LOGW(TAG, "wifi not connected, skip host monitor refresh");
        return false;
    }

    app_config_t cfg;
    config_snapshot_copy(&cfg);
    ESP_LOGI(TAG, "configured host monitor base url='%s'", cfg.host_ip);
    if (cfg.host_ip[0] == '\0') {
        ESP_LOGW(TAG, "host monitor base url empty, skip");
        return false;
    }

    char url[160];
    if (!host_monitor_metrics_url(cfg.host_ip, url, sizeof(url))) {
        ESP_LOGW(TAG, "invalid host monitor base url: %s", cfg.host_ip);
        return false;
    }

    char *buf = malloc(HTTP_BUF);
    if (!buf) {
        ESP_LOGW(TAG, "host monitor buffer alloc failed: %u bytes", (unsigned)HTTP_BUF);
        return false;
    }

    ESP_LOGI(TAG, "refresh host monitor: %s", url);
    esp_err_t err = app_http_fetch(url, false, NULL, NULL, NULL, buf, HTTP_BUF, NULL);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "host monitor fetch failed: %s", esp_err_to_name(err));
        free(buf);
        return false;
    }

    host_monitor_t next;
    bool ok = parse_metrics(buf, &next);
    free(buf);
    if (!ok) return false;

    s_latest = next;
    lvgl_port_lock();
    lv_async_call(host_async_cb, NULL);
    lvgl_port_unlock();
    ESP_LOGI(TAG, "host monitor updated: cpu=%d mem=%d disk=%d up=%s down=%s",
             next.cpu_pct, next.mem_pct, next.disk_pct, next.up_speed, next.down_speed);
    return true;
}

static void host_monitor_task(void *arg)
{
    (void)arg;
    while (1) {
        if (!s_active && !s_refresh_once) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        s_refresh_once = false;
        do_refresh();
        TickType_t wait = s_active ? pdMS_TO_TICKS(POLL_MS) : portMAX_DELAY;
        ulTaskNotifyTake(pdTRUE, wait);
    }
}

static void on_active(bool active)
{
    s_active = active;
    if (active) s_refresh_once = true;
    ESP_LOGI(TAG, "host monitor page active=%d task=%p", active ? 1 : 0, s_task);
    if (s_task) xTaskNotifyGive(s_task);
}

static void on_config_changed(void)
{
    config_snapshot_refresh();
    app_host_monitor_notify();
}

static void on_net(bool connected)
{
    if (connected) app_host_monitor_notify();
}

void app_host_monitor_notify(void)
{
    s_refresh_once = true;
    if (s_task) xTaskNotifyGive(s_task);
}

esp_err_t app_host_monitor_init(void)
{
    s_cfg_lock = xSemaphoreCreateMutex();
    if (!s_cfg_lock) return ESP_ERR_NO_MEM;
    config_snapshot_refresh();

    BaseType_t ret = xTaskCreatePinnedToCoreWithCaps(host_monitor_task, "app_host_monitor",
                                                     HOST_MONITOR_STACK, NULL, 3,
                                                     &s_task, tskNO_AFFINITY,
                                                     MALLOC_CAP_SPIRAM);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "host monitor task create failed");
        return ESP_ERR_NO_MEM;
    }

    ui_register_host_active_cb(on_active);
    app_wifi_register_observer(on_net);
    app_config_register_observer(on_config_changed);
    ESP_LOGI(TAG, "host monitor task ready task=%p stack=%u",
             s_task, (unsigned)HOST_MONITOR_STACK);
    return ESP_OK;
}
