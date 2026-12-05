#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include "esp_err.h"

typedef struct {
    char web_key[64];
    char weather_region[32];
    char claude_domain[96];   // claudeapi/claudeapi.py 接口地址（如 http://192.168.1.10:8787）
    char antigravity_domain[96]; // claudeapi/antigravityapi.py 接口地址（如 http://192.168.1.10:8788）
    char codex_domain[96];    // claude-relay-service 域名（Codex 额度来源）
    char codex_user[48];      // CRS 管理员账号：设备用它登录并自动续期 token
    char codex_pass[64];
    char codex_token[80];     // 可选：手动粘贴的管理员 token（无账号密码时使用，会过期）
    char host_ip[128];
    char xiaozhi_ota_url[128];
} app_config_t;

// 读取全部字段（缺失字段为空串）
esp_err_t app_config_load(app_config_t *out);
// 保存业务字段（保留 web_key 不动），成功后触发观察者
esp_err_t app_config_save(const app_config_t *in);
// 仅保存 web 管理密钥（设备 page11 用）。
// 注意：不会触发观察者，只有 app_config_save 才触发。
esp_err_t app_config_set_web_key(const char *key);
// 注册“配置已保存”观察者（最多 6 个）。
// 必须在单线程初始化阶段调用：并发注册不是线程安全的。
// 回调在 app_config_save 调用者的线程上同步执行（将来可能是后台/httpd 线程），
// 因此回调必须轻量且线程安全（例如发一个 FreeRTOS 任务通知）；
// 未持有 LVGL port 锁时不得直接调用 LVGL。
void app_config_register_observer(void (*cb)(void));

// 读取设备 client-id（UUID）；不存在则生成并持久化。buf 至少 37 字节。
esp_err_t app_config_get_client_id(char *buf, size_t len);

// 屏幕亮度偏好（独立于上面的业务字段，单独的 NVS 键，不触发观察者）。
// 读取：未存过时 *level/*auto_brightness 保持调用方传入的默认值。
// level 范围 5-100；auto_brightness 为 0/1。
esp_err_t app_config_load_brightness(int *level, int *auto_brightness);
esp_err_t app_config_save_brightness(int level, int auto_brightness);

// 系统音量偏好（0-100），独立保存，不触发配置观察者。
esp_err_t app_config_load_volume(int *level);
esp_err_t app_config_save_volume(int level);

// 节能偏好（独立保存，不触发配置观察者）。
// 读取：未存过时保持调用方传入的默认值。
// enabled/battery_only 为 0/1；minutes 范围 10-60。
esp_err_t app_config_load_powersave(int *enabled, int *battery_only, int *minutes);
esp_err_t app_config_save_powersave(int enabled, int battery_only, int minutes);

// "你好小智"语音唤醒开关（独立保存，不触发观察者）。未存过时保持调用方默认值。
esp_err_t app_config_load_wake_enabled(int *enabled);
esp_err_t app_config_save_wake_enabled(int enabled);

// 每日定时息屏（独立保存，不触发观察者）。未存过时保持调用方默认值。
// enabled 为 0/1；hour 范围 0-23，minute 范围 0-59。
esp_err_t app_config_load_sched_off(int *enabled, int *hour, int *minute);
esp_err_t app_config_save_sched_off(int enabled, int hour, int minute);

#endif
