# Web 管理后台 + 联网数据接入 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 为 ESP32-S3 固件加一个端口 8080 的 Web 管理后台，把后台保存的配置接入到 LVGL 时钟/预报/Claude 页，显示真实联网数据（含 SNTP 时间）。

**Architecture:** 方案 B —— 每个数据源一个独立 FreeRTOS 任务（`app_time` / `app_weather` / `app_claude`）。统一配置模块 `app_config`（NVS + 观察者）。Web 后台 `app_httpd`（`esp_http_server` + 内嵌 bg.html + cJSON）。`app_wifi` 增加"网络上线"观察者，got_ip 后通知各任务。UI 侧新增窄设置器，避免覆盖；page4 活跃状态经 `ui.h` 回调口解耦传给 `app_claude`。

**Tech Stack:** ESP-IDF (PlatformIO)、FreeRTOS 任务通知、NVS、`esp_http_server`、`esp_http_client` + `esp_crt_bundle`、`esp_netif_sntp`、cJSON、LVGL v9。

---

## 重要约定与风险

- **测试方式**：本仓库无单元测试框架；天气/Claude/Web/时间都依赖真实硬件与网络，无法在模拟器验证联网逻辑（CLAUDE.md 已说明）。因此**每个 Task 的验证 = `pio run` 编译通过 + 真机串口/浏览器手动核对**。这是遵循本项目既有实践（用户约定 > 技能默认 TDD）。
- **分支**：在 `feat/lvgl-weather-ui`（非 main，OK）。工作树已有大量未提交改动（字体/页面等进行中内容）；本计划每个 Task 只 `git add` 自己改动的文件，**不要** `git add -A`，避免裹挟无关改动。
- **gzip 风险**：QWeather 默认返回 gzip。本计划主路径请求**不带** gzip（`esp_http_client` 默认不加 `Accept-Encoding: gzip`，多数 `re.` 代理回明文 JSON）。Task 5 含一步真机核对 `Content-Encoding`；若代理强制 gzip，则需追加解压（见 Task 5 末"gzip 应急"）。
- **API key / host 写死**：QWeather API key `489dfbdf94604d91a79eadc646757b64` 与 host `k636x8g66e.re.qweatherapi.com` 作为宏；仅地区编号可配。Claude 域名从配置取，不写死。
- **TLS 根证书**：用 IDF 内置 `esp_crt_bundle`（menuconfig 默认开启 `CONFIG_MBEDTLS_CERTIFICATE_BUNDLE`）。Task 5 第 1 步会确认/打开该选项。
- **NVS 已初始化**：`app_wifi_init` 已 `nvs_flash_init`。`app_config` 的 `ensure_nvs` 必须容忍重复初始化（`ESP_ERR_INVALID_STATE`→OK），与现有 `app_service_config.c` 一致。

## 文件结构

| 文件 | 动作 | 职责 |
|---|---|---|
| `src/app_config.h` / `src/app_config.c` | 由 `app_service_config.*` 重命名扩展 | 统一 NVS 配置（5 字段）+ 变更观察者 |
| `src/app_service_config.h` / `.c` | 删除 | 被 app_config 取代 |
| `src/CMakeLists.txt` | 改 | 换源文件、加 `app_httpd/app_time/app_weather/app_claude/app_http`、`EMBED_TXTFILES`、`PRIV_REQUIRES` |
| `src/web/bg.html` | 移动+改造 | Web 后台前端（真接口） |
| `src/app_httpd.h` / `.c` | 新建 | 8080 Web 服务器 + 4 接口 |
| `src/app_http.h` / `.c` | 新建 | 共享 HTTPS 抓取助手（GET/POST→缓冲） |
| `src/app_time.h` / `.c` | 新建 | SNTP + 1Hz 时间任务 |
| `src/app_weather.h` / `.c` | 新建 | QWeather now+3d 抓取与落 UI |
| `src/app_claude.h` / `.c` | 新建 | Claude 额度抓取（页面活跃 30s）与落 UI |
| `src/app_wifi.h` / `.c` | 改 | 增加"网络上线"观察者 |
| `src/main.c` | 改 | 启动各模块 |
| `ui/ui_data.h` | 改 | 声明 3 个窄设置器 |
| `ui/ui.h` / `ui/ui.c` | 改 | page4 活跃回调注册口 |
| `ui/pages/ui_page5_settings.c` | 改 | 文案：web管理 |
| `ui/pages/ui_page11_service.c` | 改 | 单密钥字段 + app_config |
| `ui/pages/ui_page2_clock.c` | 改 | `ui_clock_weather_update` / `ui_clock_time_update` |
| `ui/pages/ui_page4_claude.c` | 改 | `ui_claude_usage_update` + 活跃事件 + 刷新热区 |
| `bg.html` (根目录) | 删除 | 移到 src/web/ |

---

## Task 1: 配置层 app_config + 设备端 UI 文案/单密钥

**Files:**
- Create: `src/app_config.h`, `src/app_config.c`
- Delete: `src/app_service_config.h`, `src/app_service_config.c`
- Modify: `src/CMakeLists.txt:13`
- Modify: `ui/pages/ui_page5_settings.c:33`
- Rewrite: `ui/pages/ui_page11_service.c`

- [ ] **Step 1: 新建 `src/app_config.h`**

```c
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include "esp_err.h"

typedef struct {
    char web_key[64];
    char weather_region[32];
    char claude_domain[96];
    char claude_appid[64];
    char host_ip[16];
} app_config_t;

// 读取全部字段（缺失字段为空串）
esp_err_t app_config_load(app_config_t *out);
// 保存 4 个业务字段（保留 web_key 不动），成功后触发观察者
esp_err_t app_config_save(const app_config_t *in);
// 仅保存 web 管理密钥（设备 page11 用）
esp_err_t app_config_set_web_key(const char *key);
// 注册“配置已保存”观察者（最多 4 个）
void app_config_register_observer(void (*cb)(void));

#endif
```

- [ ] **Step 2: 新建 `src/app_config.c`**

```c
#include "app_config.h"

#include <stdbool.h>
#include <string.h>

#include "esp_check.h"
#include "esp_err.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#define CFG_NS "app_cfg"
#define K_WEB_KEY "web_key"
#define K_REGION "region"
#define K_DOMAIN "claude_dom"
#define K_APPID "claude_app"
#define K_HOST_IP "host_ip"
#define CFG_MAX_OBSERVERS 4

static const char *TAG = "app_config";
static bool s_nvs_ready;
static void (*s_observers[CFG_MAX_OBSERVERS])(void);
static int s_observer_count;

static esp_err_t ensure_nvs(void)
{
    if (s_nvs_ready) return ESP_OK;
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), TAG, "NVS erase failed");
        err = nvs_flash_init();
    }
    if (err == ESP_ERR_INVALID_STATE) err = ESP_OK;  // app_wifi 已初始化
    if (err == ESP_OK) s_nvs_ready = true;
    return err;
}

static void load_str(nvs_handle_t h, const char *key, char *buf, size_t len)
{
    size_t l = len;
    if (nvs_get_str(h, key, buf, &l) != ESP_OK) buf[0] = '\0';
}

esp_err_t app_config_load(app_config_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");

    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(CFG_NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;  // 还没存过
    if (err != ESP_OK) return err;

    load_str(h, K_WEB_KEY, out->web_key, sizeof(out->web_key));
    load_str(h, K_REGION, out->weather_region, sizeof(out->weather_region));
    load_str(h, K_DOMAIN, out->claude_domain, sizeof(out->claude_domain));
    load_str(h, K_APPID, out->claude_appid, sizeof(out->claude_appid));
    load_str(h, K_HOST_IP, out->host_ip, sizeof(out->host_ip));
    nvs_close(h);
    return ESP_OK;
}

static void notify_observers(void)
{
    for (int i = 0; i < s_observer_count; i++) {
        if (s_observers[i]) s_observers[i]();
    }
}

esp_err_t app_config_save(const app_config_t *in)
{
    if (!in) return ESP_ERR_INVALID_ARG;
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");

    nvs_handle_t h = 0;
    ESP_RETURN_ON_ERROR(nvs_open(CFG_NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_str(h, K_REGION, in->weather_region);
    if (err == ESP_OK) err = nvs_set_str(h, K_DOMAIN, in->claude_domain);
    if (err == ESP_OK) err = nvs_set_str(h, K_APPID, in->claude_appid);
    if (err == ESP_OK) err = nvs_set_str(h, K_HOST_IP, in->host_ip);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) notify_observers();
    return err;
}

esp_err_t app_config_set_web_key(const char *key)
{
    ESP_RETURN_ON_ERROR(ensure_nvs(), TAG, "nvs");
    nvs_handle_t h = 0;
    ESP_RETURN_ON_ERROR(nvs_open(CFG_NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_str(h, K_WEB_KEY, key ? key : "");
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

void app_config_register_observer(void (*cb)(void))
{
    if (cb && s_observer_count < CFG_MAX_OBSERVERS) {
        s_observers[s_observer_count++] = cb;
    }
}
```

- [ ] **Step 3: 删除旧文件**

```bash
git rm src/app_service_config.h src/app_service_config.c
```

- [ ] **Step 4: 改 `src/CMakeLists.txt` 第 13 行**

把 `"app_service_config.c"` 改成 `"app_config.c"`：

```cmake
        "app_wifi.c"
        "app_config.c"
        "lvgl_port.c"
```

- [ ] **Step 5: 改 page5 文案（`ui/pages/ui_page5_settings.c:33`）**

把这一行：

```c
        {&icon_settings_service, "服务接口", "设置服务账号和密码", 11},
```

改为：

```c
        {&icon_settings_service, "web管理", "设置web管理密钥", 11},
```

- [ ] **Step 6: 重写 `ui/pages/ui_page11_service.c`（单密钥字段 + app_config）**

整文件替换为：

```c
#include "ui_page11_service.h"

#include <stdbool.h>
#include <stdint.h>

#include "app_config.h"
#include "../assets/ui_assets.h"
#include "../ui.h"
#include "../ui_fonts.h"
#include "../ui_theme.h"

static lv_obj_t *ta_key, *l_status, *kb;

static const char * const kb_lower_map[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", "Del", "\n",
    "@", "#", "_", "-", ".", "OK", ""
};

static const char * const kb_upper_map[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", "Del", "\n",
    "@", "#", "_", "-", ".", "OK", ""
};

static lv_obj_t *create_input(lv_obj_t *parent, int y, bool password)
{
    ui_panel(parent, 18, y - 4, 440, 52, 14, lv_color_hex(0x0A1E33), lv_color_hex(0x244668), 1);
    lv_obj_t *ta = lv_textarea_create(parent);
    lv_obj_set_pos(ta, 32, y);
    lv_obj_set_size(ta, 396, 44);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_max_length(ta, 63);
    lv_textarea_set_password_mode(ta, password);
    lv_obj_set_style_bg_opa(ta, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ta, 0, 0);
    lv_obj_set_style_outline_width(ta, 0, 0);
    lv_obj_set_style_pad_left(ta, 6, 0);
    lv_obj_set_style_pad_right(ta, 6, 0);
    lv_obj_set_style_text_font(ta, &font_ui_18_600, 0);
    lv_obj_set_style_text_color(ta, C_TXT, 0);
    lv_obj_set_style_text_color(ta, C_TXT, LV_PART_CURSOR);
    return ta;
}

static void keyboard_show(lv_obj_t *ta)
{
    if (!kb || !ta) return;
    lv_textarea_set_cursor_pos(ta, LV_TEXTAREA_CURSOR_LAST);
    lv_obj_add_state(ta, LV_STATE_FOCUSED);
    lv_obj_clear_flag(kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(kb);
}

static void keyboard_hide(void)
{
    if (ta_key) lv_obj_remove_state(ta_key, LV_STATE_FOCUSED);
    if (kb) lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
}

static void key_tap_cb(lv_event_t *e)
{
    (void)e;
    keyboard_show(ta_key);
}

static void keyboard_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_VALUE_CHANGED) return;
    uint32_t id = lv_buttonmatrix_get_selected_button(kb);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
    const char *txt = lv_buttonmatrix_get_button_text(kb, id);
    if (!txt) return;

    if (lv_strcmp(txt, "Del") == 0) {
        lv_textarea_delete_char(ta_key);
    } else if (lv_strcmp(txt, "OK") == 0) {
        keyboard_hide();
    } else if (lv_strcmp(txt, "ABC") == 0) {
        lv_buttonmatrix_set_map(kb, kb_upper_map);
    } else if (lv_strcmp(txt, "abc") == 0) {
        lv_buttonmatrix_set_map(kb, kb_lower_map);
    } else {
        lv_textarea_add_text(ta_key, txt);
    }
}

static void save_cb(lv_event_t *e)
{
    (void)e;
    keyboard_hide();
    esp_err_t err = app_config_set_web_key(lv_textarea_get_text(ta_key));
    lv_label_set_text(l_status, err == ESP_OK ? "保存成功" : "保存失败");
}

static void service_load_async_cb(void *user_data)
{
    (void)user_data;
    app_config_t cfg;
    if (app_config_load(&cfg) == ESP_OK) {
        lv_textarea_set_text(ta_key, cfg.web_key);
    }
}

static void screen_loaded_cb(lv_event_t *e)
{
    (void)e;
    keyboard_hide();
    lv_label_set_text(l_status, "");
    lv_async_call(service_load_async_cb, NULL);
}

lv_obj_t *ui_page11_service_create(void)
{
    lv_obj_t *s = lv_obj_create(NULL);
    ui_screen_base(s);
    ui_img_size(s, &icon_back, 18, 14, 36, 40);
    ui_label(s, "web管理", 170, 24, 150, &font_ui_20_800, C_TXT, LV_TEXT_ALIGN_CENTER);

    ui_label(s, "密钥", 26, 96, 60, &font_ui_13_500, C_TXT, LV_TEXT_ALIGN_LEFT);
    ta_key = create_input(s, 126, true);
    ui_hotzone(s, 26, 120, 410, 58, key_tap_cb, NULL);

    ui_panel(s, 74, 200, 366, 36, 5, lv_color_hex(0x0A63E8), C_BG, 0);
    ui_label(s, "保存", 74, 209, 366, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_hotzone(s, 74, 200, 366, 36, save_cb, NULL);
    l_status = ui_label(s, "", 26, 176, 420, &font_ui_14_500, C_TXT2, LV_TEXT_ALIGN_CENTER);
    ui_hotzone(s, 18, 14, 36, 40, ui_back_cb, (void *)(intptr_t)11);

    kb = lv_buttonmatrix_create(s);
    lv_obj_set_pos(kb, 0, 214);
    lv_obj_set_size(kb, 480, 106);
    lv_buttonmatrix_set_map(kb, kb_lower_map);
    lv_obj_set_style_text_font(kb, &font_ui_13_500, 0);
    lv_obj_set_style_bg_color(kb, lv_color_hex(0x06192C), 0);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(kb, lv_color_hex(0x102B47), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(0x0A63E8), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(kb, C_TXT, LV_PART_ITEMS);
    lv_obj_set_style_border_width(kb, 1, LV_PART_ITEMS);
    lv_obj_set_style_border_color(kb, lv_color_hex(0x244668), LV_PART_ITEMS);
    lv_obj_set_style_pad_all(kb, 2, 0);
    lv_obj_set_style_pad_row(kb, 1, 0);
    lv_obj_set_style_pad_column(kb, 1, 0);
    lv_obj_add_event_cb(kb, keyboard_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);

    return s;
}
```

- [ ] **Step 7: 编译**

Run: `pio run`
Expected: `SUCCESS`（无 `app_service_config` 未定义、无 page11 报错）。

- [ ] **Step 8: 提交**

```bash
git add src/app_config.h src/app_config.c src/CMakeLists.txt \
        ui/pages/ui_page5_settings.c ui/pages/ui_page11_service.c
git rm --cached src/app_service_config.h src/app_service_config.c 2>/dev/null; true
git commit -m "feat(config): unify NVS config in app_config; page5/11 web 管理"
```

---

## Task 2: UI 窄设置器 + page4 活跃回调口

**Files:**
- Modify: `ui/ui_data.h:25` 区域（时钟）、`:55`（claude）
- Modify: `ui/ui.h`, `ui/ui.c`
- Modify: `ui/pages/ui_page2_clock.c`
- Modify: `ui/pages/ui_page4_claude.c`

- [ ] **Step 1: `ui/ui_data.h` 声明窄设置器**

在 `void ui_clock_sensor_update(int temperature, int humidity);`（第 26 行）下面加：

```c
void ui_clock_weather_update(const char *weather_text, weather_icon_t icon);
void ui_clock_time_update(const char *date, const char *weekday, const char *time_str);
```

在 `void ui_claude_update(claude_usage_t *d);`（第 55 行）下面加：

```c
void ui_claude_usage_update(const char *daily_cost, int daily_pct,
                            const char *week_cost, int week_pct,
                            const char *update_str);
```

- [ ] **Step 2: `ui/ui.h` 增加回调口**

在 `void ui_back_cb(lv_event_t *e);` 下面加：

```c
// page4 (Claude 页) 显示/隐藏时触发；固件注册以控制抓取
void ui_register_claude_active_cb(void (*cb)(bool active));
// page4 内部在 LOADED/UNLOADED 时调用（未注册则空操作）
void ui_claude_active_notify(bool active);
```

- [ ] **Step 3: `ui/ui.c` 实现回调口**

在文件顶部静态变量区（`static const int s_parent...` 之后）加：

```c
static void (*s_claude_active_cb)(bool active);

void ui_register_claude_active_cb(void (*cb)(bool active)) {
    s_claude_active_cb = cb;
}

void ui_claude_active_notify(bool active) {
    if (s_claude_active_cb) s_claude_active_cb(active);
}
```

- [ ] **Step 4: `ui/pages/ui_page2_clock.c` 实现两个窄设置器**

在 `ui_clock_sensor_update(...)` 函数后面（第 49 行后）加：

```c
void ui_clock_weather_update(const char *weather_text, weather_icon_t icon) {
    if (!l_wx || !i_wx) return;
    lv_label_set_text(l_wx, weather_text);
    lv_image_set_src(i_wx, ui_weather_icon(icon));
}

void ui_clock_time_update(const char *date, const char *weekday, const char *time_str) {
    if (!l_date || !l_week || !l_time) return;
    lv_label_set_text(l_date, date);
    lv_label_set_text(l_week, weekday);
    lv_label_set_text(l_time, time_str);
}
```

- [ ] **Step 5: `ui/pages/ui_page4_claude.c` 实现 usage 设置器 + 活跃事件 + 刷新热区**

在 `ui_claude_update(...)` 函数后面（第 48 行后）加：

```c
void ui_claude_usage_update(const char *daily_cost, int daily_pct,
                            const char *week_cost, int week_pct,
                            const char *update_str) {
    char t[40];
    if (l_dcost) lv_label_set_text(l_dcost, daily_cost);
    if (b_daily) lv_bar_set_value(b_daily, daily_pct, LV_ANIM_OFF);
    if (l_dpct) { snprintf(t, sizeof t, "%d%%", daily_pct); lv_label_set_text(l_dpct, t); }
    if (l_mcost) lv_label_set_text(l_mcost, week_cost);
    if (b_model) lv_bar_set_value(b_model, week_pct, LV_ANIM_OFF);
    if (l_mpct) { snprintf(t, sizeof t, "%d%%", week_pct); lv_label_set_text(l_mpct, t); }
    if (l_upd && update_str) lv_label_set_text(l_upd, update_str);
}

static void claude_screen_event_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCREEN_LOADED) ui_claude_active_notify(true);
    else if (code == LV_EVENT_SCREEN_UNLOADED) ui_claude_active_notify(false);
}

static void claude_refresh_cb(lv_event_t *e) {
    (void)e;
    ui_claude_active_notify(true);  // 复用活跃通知 → 固件立即重抓
}
```

在 `ui_page4_claude_create(...)` 里，`ui_hotzone(s, 12, 8, 38, 40, ui_back_cb, ...)` 之后、`return s;` 之前加：

```c
    ui_hotzone(s, 430, 8, 40, 40, claude_refresh_cb, NULL);   // 右上角刷新图标热区
    lv_obj_add_event_cb(s, claude_screen_event_cb, LV_EVENT_SCREEN_LOADED, NULL);
    lv_obj_add_event_cb(s, claude_screen_event_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
```

- [ ] **Step 6: 编译**

Run: `pio run`
Expected: `SUCCESS`。

- [ ] **Step 7: 提交**

```bash
git add ui/ui_data.h ui/ui.h ui/ui.c ui/pages/ui_page2_clock.c ui/pages/ui_page4_claude.c
git commit -m "feat(ui): narrow setters for clock/claude + page4 active callback"
```

---

## Task 3: Web 后台 app_httpd（含 bg.html 迁移与改造）

**Files:**
- Move: `bg.html` → `src/web/bg.html`（并改造前端 JS）
- Create: `src/app_httpd.h`, `src/app_httpd.c`
- Modify: `src/CMakeLists.txt`（SRCS、EMBED_TXTFILES、PRIV_REQUIRES）
- Modify: `src/main.c`

- [ ] **Step 1: 移动 bg.html**

```bash
mkdir -p src/web
git mv bg.html src/web/bg.html
```

- [ ] **Step 2: 改造 `src/web/bg.html` 的 `<script>`**

把第 167 行起整个 `<script>...</script>` 替换为（页面 HTML/CSS 结构不动）：

```html
<script>
let SECRET = "";

async function login() {
  const key = document.getElementById("secretKey").value.trim();
  if (!key) { alert("请输入秘钥"); return; }
  try {
    const r = await fetch("/api/login", {
      method: "POST",
      headers: { "content-type": "application/json" },
      body: JSON.stringify({ key })
    });
    if (!r.ok) { alert(r.status === 401 ? "密钥错误或未设置" : "登录失败"); return; }
    SECRET = key;
    document.getElementById("loginPage").style.display = "none";
    document.getElementById("settingsPage").style.display = "flex";
    await loadConfig();
  } catch (e) { alert("网络错误"); }
}

async function loadConfig() {
  try {
    const r = await fetch("/api/config", { headers: { "X-Web-Key": SECRET } });
    if (!r.ok) return;
    const s = await r.json();
    document.getElementById("weatherRegion").value = s.weatherRegion || "";
    document.getElementById("claudeDomain").value = s.claudeDomain || "";
    document.getElementById("claudeAppId").value = s.claudeAppId || "";
    document.getElementById("hostIp").value = s.hostIp || "";
  } catch (e) {}
}

async function saveSettings() {
  const body = {
    weatherRegion: document.getElementById("weatherRegion").value.trim(),
    claudeDomain: document.getElementById("claudeDomain").value.trim(),
    claudeAppId: document.getElementById("claudeAppId").value.trim(),
    hostIp: document.getElementById("hostIp").value.trim()
  };
  try {
    const r = await fetch("/api/config", {
      method: "POST",
      headers: { "content-type": "application/json", "X-Web-Key": SECRET },
      body: JSON.stringify(body)
    });
    alert(r.ok ? "保存成功" : "保存失败");
  } catch (e) { alert("网络错误"); }
}
</script>
```

- [ ] **Step 3: 新建 `src/app_httpd.h`**

```c
#ifndef APP_HTTPD_H
#define APP_HTTPD_H

#include "esp_err.h"

esp_err_t app_httpd_start(void);  // 在 8080 端口启动 Web 后台

#endif
```

- [ ] **Step 4: 新建 `src/app_httpd.c`**

```c
#include "app_httpd.h"

#include <string.h>

#include "app_config.h"
#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_log.h"

static const char *TAG = "app_httpd";

extern const char bg_html_start[] asm("_binary_bg_html_start");
extern const char bg_html_end[]   asm("_binary_bg_html_end");

#define BODY_MAX 512

static esp_err_t read_body(httpd_req_t *req, char *buf, size_t cap)
{
    int total = req->content_len;
    if (total <= 0 || total >= (int)cap) return ESP_FAIL;
    int off = 0;
    while (off < total) {
        int r = httpd_req_recv(req, buf + off, total - off);
        if (r <= 0) return ESP_FAIL;
        off += r;
    }
    buf[off] = '\0';
    return ESP_OK;
}

static bool key_matches(const char *candidate)
{
    if (!candidate || candidate[0] == '\0') return false;
    app_config_t cfg;
    if (app_config_load(&cfg) != ESP_OK) return false;
    if (cfg.web_key[0] == '\0') return false;  // 未设密钥 → 拒绝
    return strcmp(candidate, cfg.web_key) == 0;
}

static esp_err_t root_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, bg_html_start, bg_html_end - bg_html_start - 1);
    return ESP_OK;
}

static esp_err_t login_post(httpd_req_t *req)
{
    char body[BODY_MAX];
    if (read_body(req, body, sizeof(body)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
        return ESP_OK;
    }
    cJSON *root = cJSON_Parse(body);
    const cJSON *key = root ? cJSON_GetObjectItem(root, "key") : NULL;
    bool ok = key && cJSON_IsString(key) && key_matches(key->valuestring);
    cJSON_Delete(root);
    if (!ok) {
        httpd_resp_set_status(req, "401 Unauthorized");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false}");
        return ESP_OK;
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true}");
    return ESP_OK;
}

static bool check_header_key(httpd_req_t *req)
{
    char key[64] = {0};
    if (httpd_req_get_hdr_value_str(req, "X-Web-Key", key, sizeof(key)) != ESP_OK) return false;
    return key_matches(key);
}

static esp_err_t config_get(httpd_req_t *req)
{
    if (!check_header_key(req)) { httpd_resp_set_status(req, "401 Unauthorized"); httpd_resp_sendstr(req, "{}"); return ESP_OK; }
    app_config_t cfg;
    app_config_load(&cfg);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "weatherRegion", cfg.weather_region);
    cJSON_AddStringToObject(o, "claudeDomain", cfg.claude_domain);
    cJSON_AddStringToObject(o, "claudeAppId", cfg.claude_appid);
    cJSON_AddStringToObject(o, "hostIp", cfg.host_ip);
    char *txt = cJSON_PrintUnformatted(o);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, txt);
    cJSON_free(txt);
    cJSON_Delete(o);
    return ESP_OK;
}

static void copy_json_str(const cJSON *root, const char *name, char *dst, size_t cap)
{
    const cJSON *it = cJSON_GetObjectItem(root, name);
    if (it && cJSON_IsString(it) && it->valuestring) {
        strncpy(dst, it->valuestring, cap - 1);
        dst[cap - 1] = '\0';
    } else {
        dst[0] = '\0';
    }
}

static esp_err_t config_post(httpd_req_t *req)
{
    if (!check_header_key(req)) { httpd_resp_set_status(req, "401 Unauthorized"); httpd_resp_sendstr(req, "{\"ok\":false}"); return ESP_OK; }
    char body[BODY_MAX];
    if (read_body(req, body, sizeof(body)) != ESP_OK) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body"); return ESP_OK; }
    cJSON *root = cJSON_Parse(body);
    if (!root) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json"); return ESP_OK; }

    app_config_t cfg;
    app_config_load(&cfg);  // 保留 web_key
    copy_json_str(root, "weatherRegion", cfg.weather_region, sizeof(cfg.weather_region));
    copy_json_str(root, "claudeDomain", cfg.claude_domain, sizeof(cfg.claude_domain));
    copy_json_str(root, "claudeAppId", cfg.claude_appid, sizeof(cfg.claude_appid));
    copy_json_str(root, "hostIp", cfg.host_ip, sizeof(cfg.host_ip));
    cJSON_Delete(root);

    esp_err_t err = app_config_save(&cfg);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, err == ESP_OK ? "{\"ok\":true}" : "{\"ok\":false}");
    return ESP_OK;
}

esp_err_t app_httpd_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 8080;
    config.lru_purge_enable = true;
    httpd_handle_t server = NULL;
    ESP_RETURN_ON_ERROR(httpd_start(&server, &config), TAG, "httpd_start");

    httpd_uri_t routes[] = {
        { .uri = "/",            .method = HTTP_GET,  .handler = root_get },
        { .uri = "/api/login",   .method = HTTP_POST, .handler = login_post },
        { .uri = "/api/config",  .method = HTTP_GET,  .handler = config_get },
        { .uri = "/api/config",  .method = HTTP_POST, .handler = config_post },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        httpd_register_uri_handler(server, &routes[i]);
    }
    ESP_LOGI(TAG, "web admin on :8080");
    return ESP_OK;
}
```

> 注：`ESP_RETURN_ON_ERROR` 需要 `#include "esp_check.h"`。在文件顶部 include 区补上 `#include "esp_check.h"`。

- [ ] **Step 5: 改 `src/CMakeLists.txt`**

SRCS 里 `app_config.c` 后加 `"app_httpd.c"`；在 `idf_component_register(` 末尾、`PRIV_REQUIRES` 前加 EMBED：

```cmake
idf_component_register(
    SRCS
        "main.c"
        "bsp_display.c"
        "bsp_touch.c"
        "app_aht20.c"
        "app_wifi.c"
        "app_config.c"
        "app_httpd.c"
        "lvgl_port.c"
        ${UI_SRC}
    INCLUDE_DIRS
        "."
        ".."
        "../ui"
        "../ui/assets"
    EMBED_TXTFILES
        "web/bg.html"
    PRIV_REQUIRES
        driver
        esp_timer
        esp_lcd
        esp_event
        esp_netif
        esp_wifi
        esp_http_server
        json
        nvs_flash
        lvgl
)
```

（`json` 提供 cJSON，`esp_http_server` 提供 Web 服务器。）

- [ ] **Step 6: 改 `src/main.c` 启动 Web 后台**

include 区加 `#include "app_httpd.h"`；在 `app_aht20_init()` 之后加：

```c
    esp_err_t httpd_ret = app_httpd_start();
    if (httpd_ret != ESP_OK) {
        ESP_LOGE(TAG, "httpd start failed: %s", esp_err_to_name(httpd_ret));
    }
```

- [ ] **Step 7: 编译**

Run: `pio run`
Expected: `SUCCESS`（cJSON / esp_http_server / `_binary_bg_html_start` 均解析成功）。

- [ ] **Step 8: 真机验证**

1. `pio run -t upload && pio device monitor -b 115200`，等连上 WiFi，串口记下设备 IP，看到 `web admin on :8080`。
2. 设备上先在 page11 设一个密钥（如 `abc123`）保存。
3. 浏览器开 `http://<设备IP>:8080`：用错密钥 → 提示错误；用 `abc123` → 进入设置页。
4. 填 4 项保存 → "保存成功"。刷新浏览器重登 → 4 项回填正确（NVS 持久化）。

- [ ] **Step 9: 提交**

```bash
git add src/web/bg.html src/app_httpd.h src/app_httpd.c src/CMakeLists.txt src/main.c
git rm --cached bg.html 2>/dev/null; true
git commit -m "feat(httpd): web admin on :8080 with login + config api"
```

---

## Task 4: app_wifi 网络上线观察者 + app_time（SNTP 时间）

**Files:**
- Modify: `src/app_wifi.h`, `src/app_wifi.c`
- Create: `src/app_time.h`, `src/app_time.c`
- Modify: `src/CMakeLists.txt`（SRCS、PRIV_REQUIRES 加 `esp_netif` 已有；SNTP 在 `esp_netif`/`lwip` 内）
- Modify: `src/main.c`

- [ ] **Step 1: `src/app_wifi.h` 增加观察者 + 连接查询**

在最后一个声明后加：

```c
bool app_wifi_is_connected(void);
// 网络上线/下线时回调（connected=true 表示刚拿到 IP）
void app_wifi_register_observer(void (*cb)(bool connected));
```

- [ ] **Step 2: `src/app_wifi.c` 实现观察者**

在静态变量区加：

```c
#define WIFI_MAX_OBSERVERS 4
static void (*s_net_observers[WIFI_MAX_OBSERVERS])(bool);
static int s_net_observer_count;

static void notify_net_observers(bool connected)
{
    for (int i = 0; i < s_net_observer_count; i++) {
        if (s_net_observers[i]) s_net_observers[i](connected);
    }
}
```

在文件末尾加：

```c
bool app_wifi_is_connected(void)
{
    bool c;
    state_lock();
    c = s_connected;
    state_unlock();
    return c;
}

void app_wifi_register_observer(void (*cb)(bool connected))
{
    if (cb && s_net_observer_count < WIFI_MAX_OBSERVERS) {
        s_net_observers[s_net_observer_count++] = cb;
    }
}
```

在 `ip_event_handler` 末尾（`if (need_scan) app_wifi_scan();` 之后）加：

```c
    notify_net_observers(true);
```

在 `wifi_event_handler` 里设置 `s_connected = false;` 的那段之后（约第 405 行 `s_connected_ssid[0] = '\0';` 之后、`state_unlock()` 之后）加：

```c
    notify_net_observers(false);
```

> 实现者注意：`notify_net_observers` 必须在 `state_unlock()` 之后调用（回调里可能再抓状态，避免死锁）。

- [ ] **Step 3: 新建 `src/app_time.h`**

```c
#ifndef APP_TIME_H
#define APP_TIME_H

#include "esp_err.h"

esp_err_t app_time_init(void);  // 注册网络观察者 + 起 1Hz 时钟任务

#endif
```

- [ ] **Step 4: 新建 `src/app_time.c`**

```c
#include "app_time.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "app_wifi.h"
#include "ui_data.h"

static const char *TAG = "app_time";
static bool s_sntp_started;

static const char *const WEEKDAYS[7] = {
    "星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"
};

typedef struct { char date[24]; char week[12]; char tstr[12]; } time_strs_t;
static time_strs_t s_strs;

static void time_async_cb(void *arg)
{
    (void)arg;
    ui_clock_time_update(s_strs.date, s_strs.week, s_strs.tstr);
}

static void start_sntp_once(bool connected)
{
    if (!connected || s_sntp_started) return;
    s_sntp_started = true;
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(
        2, ESP_SNTP_SERVER_LIST("ntp.aliyun.com", "ntp1.aliyun.com"));
    esp_netif_sntp_init(&cfg);
    setenv("TZ", "CST-8", 1);
    tzset();
    if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000)) != ESP_OK) {
        ESP_LOGW(TAG, "SNTP sync timeout (will keep retrying in bg)");
    } else {
        ESP_LOGI(TAG, "SNTP synced");
    }
}

static void time_task(void *arg)
{
    (void)arg;
    while (1) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        snprintf(s_strs.date, sizeof(s_strs.date), "%d年%d月%d日",
                 tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
        strncpy(s_strs.week, WEEKDAYS[tm.tm_wday % 7], sizeof(s_strs.week) - 1);
        snprintf(s_strs.tstr, sizeof(s_strs.tstr), "%02d:%02d:%02d",
                 tm.tm_hour, tm.tm_min, tm.tm_sec);
        lvgl_port_lock();
        lv_async_call(time_async_cb, NULL);
        lvgl_port_unlock();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

esp_err_t app_time_init(void)
{
    app_wifi_register_observer(start_sntp_once);
    if (app_wifi_is_connected()) start_sntp_once(true);
    BaseType_t ret = xTaskCreate(time_task, "app_time", 4096, NULL, 2, NULL);
    return ret == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
```

- [ ] **Step 5: 改 `src/CMakeLists.txt` SRCS 加 `"app_time.c"`**

在 `"app_httpd.c"` 后加一行 `"app_time.c"`。

- [ ] **Step 6: 改 `src/main.c` 启动时间模块**

include 加 `#include "app_time.h"`；在 `app_httpd_start()` 之后加：

```c
    esp_err_t time_ret = app_time_init();
    if (time_ret != ESP_OK) {
        ESP_LOGE(TAG, "time init failed: %s", esp_err_to_name(time_ret));
    }
```

- [ ] **Step 7: 编译**

Run: `pio run`
Expected: `SUCCESS`。

- [ ] **Step 8: 真机验证**

烧录后串口看 `SNTP synced`；时钟页（page2）日期/星期/时间正确且每秒走动；温湿度仍来自 AHT20 不受影响。

- [ ] **Step 9: 提交**

```bash
git add src/app_wifi.h src/app_wifi.c src/app_time.h src/app_time.c src/CMakeLists.txt src/main.c
git commit -m "feat(time): SNTP clock + wifi net-up observer"
```

---

## Task 5: 共享 HTTPS 助手 app_http + 天气 app_weather

**Files:**
- Create: `src/app_http.h`, `src/app_http.c`
- Create: `src/app_weather.h`, `src/app_weather.c`
- Modify: `src/CMakeLists.txt`（SRCS + PRIV_REQUIRES 加 `esp_http_client`、`esp-tls`、`mbedtls`）
- Modify: `src/main.c`

- [ ] **Step 1: 确认 TLS 证书包已开启**

Run: `grep -i CERTIFICATE_BUNDLE sdkconfig.esp32-s3-devkitm-1 || true`
Expected: 看到 `CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y`。若没有，编辑 `sdkconfig.esp32-s3-devkitm-1` 加 `CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y` 与 `CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_DEFAULT_FULL=y`。

- [ ] **Step 2: 新建 `src/app_http.h`**

```c
#ifndef APP_HTTP_H
#define APP_HTTP_H

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

// HTTPS GET/POST 到内存缓冲。method_post=false 为 GET。
// header_name/header_value 可为 NULL（无额外头）。body 仅 POST 用。
// 成功时 out 以 '\0' 结尾，*out_len 为字节数。
esp_err_t app_http_fetch(const char *url, bool method_post,
                         const char *header_name, const char *header_value,
                         const char *body,
                         char *out, size_t out_cap, size_t *out_len);

#endif
```

- [ ] **Step 3: 新建 `src/app_http.c`**

```c
#include "app_http.h"

#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"

static const char *TAG = "app_http";

typedef struct { char *buf; size_t cap; size_t len; } accum_t;

static esp_err_t on_event(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_DATA) {
        accum_t *a = (accum_t *)evt->user_data;
        if (a && a->len + evt->data_len < a->cap) {
            memcpy(a->buf + a->len, evt->data, evt->data_len);
            a->len += evt->data_len;
        }
    }
    return ESP_OK;
}

esp_err_t app_http_fetch(const char *url, bool method_post,
                         const char *header_name, const char *header_value,
                         const char *body,
                         char *out, size_t out_cap, size_t *out_len)
{
    if (!url || !out || out_cap == 0) return ESP_ERR_INVALID_ARG;
    accum_t acc = { .buf = out, .cap = out_cap, .len = 0 };

    esp_http_client_config_t cfg = {
        .url = url,
        .method = method_post ? HTTP_METHOD_POST : HTTP_METHOD_GET,
        .event_handler = on_event,
        .user_data = &acc,
        .timeout_ms = 10000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 2048,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return ESP_FAIL;

    if (header_name && header_value) esp_http_client_set_header(cli, header_name, header_value);
    if (method_post) {
        esp_http_client_set_header(cli, "Content-Type", "application/json");
        esp_http_client_set_post_field(cli, body ? body : "", body ? strlen(body) : 0);
    }

    esp_err_t err = esp_http_client_perform(cli);
    int status = esp_http_client_get_status_code(cli);
    esp_http_client_cleanup(cli);

    if (err != ESP_OK) { ESP_LOGW(TAG, "%s: %s", url, esp_err_to_name(err)); return err; }
    if (status != 200) { ESP_LOGW(TAG, "%s: HTTP %d", url, status); return ESP_FAIL; }
    out[acc.len] = '\0';
    if (out_len) *out_len = acc.len;
    return ESP_OK;
}
```

- [ ] **Step 4: 新建 `src/app_weather.h`**

```c
#ifndef APP_WEATHER_H
#define APP_WEATHER_H

#include "esp_err.h"

esp_err_t app_weather_init(void);  // 起天气任务 + 注册网络/配置观察者
void app_weather_notify(void);     // 唤醒任务立即重抓

#endif
```

- [ ] **Step 5: 新建 `src/app_weather.c`**

```c
#include "app_weather.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "app_config.h"
#include "app_http.h"
#include "app_wifi.h"
#include "ui_data.h"

#define QW_HOST "k636x8g66e.re.qweatherapi.com"
#define QW_KEY  "489dfbdf94604d91a79eadc646757b64"
#define HTTP_BUF 8192
#define REFRESH_PERIOD_MS (60 * 60 * 1000)

static const char *TAG = "app_weather";
static TaskHandle_t s_task;

// QWeather 图标码 → weather_icon_t
static weather_icon_t map_icon(int code)
{
    if (code == 100 || code == 150) return WX_SUNNY;
    if ((code >= 101 && code <= 103) || (code >= 151 && code <= 153)) return WX_PARTLY;
    if (code == 104) return WX_CLOUDY;
    if (code >= 302 && code <= 304) return WX_THUNDER;
    if (code >= 300 && code <= 399) return WX_RAIN;
    if (code >= 400 && code <= 499) return WX_SNOW;
    if (code >= 500 && code <= 515) return WX_CLOUDY;
    return WX_PARTLY;
}

// ---- 落 UI（在 LVGL 上下文执行）----
static char s_now_text[16];
static weather_icon_t s_now_icon;
static forecast_data_t s_fc;

static void now_async_cb(void *a) { (void)a; ui_clock_weather_update(s_now_text, s_now_icon); }
static void fc_async_cb(void *a)  { (void)a; ui_forecast_update(&s_fc); }

static void push_now(const char *text, weather_icon_t icon)
{
    strncpy(s_now_text, text, sizeof(s_now_text) - 1);
    s_now_text[sizeof(s_now_text) - 1] = '\0';
    s_now_icon = icon;
    lvgl_port_lock(); lv_async_call(now_async_cb, NULL); lvgl_port_unlock();
}

static void push_forecast(void)
{
    lvgl_port_lock(); lv_async_call(fc_async_cb, NULL); lvgl_port_unlock();
}

static const char *jstr(const cJSON *o, const char *k)
{
    const cJSON *it = cJSON_GetObjectItem(o, k);
    return (it && cJSON_IsString(it) && it->valuestring) ? it->valuestring : "";
}

static void fetch_now(const char *region, char *buf)
{
    char url[160];
    snprintf(url, sizeof(url), "https://%s/v7/weather/now?location=%s", QW_HOST, region);
    if (app_http_fetch(url, false, "X-QW-Api-Key", QW_KEY, NULL, buf, HTTP_BUF, NULL) != ESP_OK) return;
    cJSON *root = cJSON_Parse(buf);
    const cJSON *now = root ? cJSON_GetObjectItem(root, "now") : NULL;
    if (now) {
        int code = atoi(jstr(now, "icon"));
        push_now(jstr(now, "text"), map_icon(code));
    }
    cJSON_Delete(root);
}

static void fetch_3d(const char *region, char *buf)
{
    char url[160];
    snprintf(url, sizeof(url), "https://%s/v7/weather/3d?location=%s", QW_HOST, region);
    if (app_http_fetch(url, false, "X-QW-Api-Key", QW_KEY, NULL, buf, HTTP_BUF, NULL) != ESP_OK) return;
    cJSON *root = cJSON_Parse(buf);
    const cJSON *daily = root ? cJSON_GetObjectItem(root, "daily") : NULL;
    if (cJSON_IsArray(daily)) {
        const char *names[3] = {"今天", "明天", "后天"};
        for (int i = 0; i < 3; i++) {
            const cJSON *d = cJSON_GetArrayItem(daily, i);
            if (!d) break;
            forecast_day_t *x = &s_fc.day[i];
            const char *fx = jstr(d, "fxDate");  // YYYY-MM-DD
            if (strlen(fx) >= 10) snprintf(x->date, sizeof(x->date), "%c%c/%c%c", fx[5], fx[6], fx[8], fx[9]);
            else x->date[0] = '\0';
            strncpy(x->dayname, names[i], sizeof(x->dayname) - 1);
            strncpy(x->weather, jstr(d, "textDay"), sizeof(x->weather) - 1);
            x->icon = map_icon(atoi(jstr(d, "iconDay")));
            snprintf(x->temp_range, sizeof(x->temp_range), "%s°C / %s°C", jstr(d, "tempMax"), jstr(d, "tempMin"));
            snprintf(x->humidity, sizeof(x->humidity), "%s%%", jstr(d, "humidity"));
        }
        push_forecast();
    }
    cJSON_Delete(root);
}

static void do_refresh(void)
{
    if (!app_wifi_is_connected()) return;
    app_config_t cfg;
    if (app_config_load(&cfg) != ESP_OK || cfg.weather_region[0] == '\0') {
        ESP_LOGW(TAG, "no region configured, skip");
        return;
    }
    char *buf = malloc(HTTP_BUF);
    if (!buf) return;
    fetch_now(cfg.weather_region, buf);
    fetch_3d(cfg.weather_region, buf);
    free(buf);
}

static void weather_task(void *arg)
{
    (void)arg;
    while (1) {
        do_refresh();
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(REFRESH_PERIOD_MS));
    }
}

static void on_net(bool connected) { if (connected) app_weather_notify(); }
static void on_config_changed(void) { app_weather_notify(); }

void app_weather_notify(void)
{
    if (s_task) xTaskNotifyGive(s_task);
}

esp_err_t app_weather_init(void)
{
    app_wifi_register_observer(on_net);
    app_config_register_observer(on_config_changed);
    BaseType_t ret = xTaskCreate(weather_task, "app_weather", 8192, NULL, 3, &s_task);
    return ret == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
```

> `malloc/free/atoi` 需要 `#include <stdlib.h>`，在文件顶部补上。

- [ ] **Step 6: 改 `src/CMakeLists.txt`**

SRCS 加 `"app_http.c"`、`"app_weather.c"`；`PRIV_REQUIRES` 加 `esp_http_client`、`esp-tls`、`mbedtls`：

```cmake
    PRIV_REQUIRES
        driver
        esp_timer
        esp_lcd
        esp_event
        esp_netif
        esp_wifi
        esp_http_server
        esp_http_client
        esp-tls
        mbedtls
        json
        nvs_flash
        lvgl
```

- [ ] **Step 7: 改 `src/main.c` 启动天气**

include 加 `#include "app_weather.h"`；在 `app_time_init()` 之后加：

```c
    esp_err_t weather_ret = app_weather_init();
    if (weather_ret != ESP_OK) {
        ESP_LOGE(TAG, "weather init failed: %s", esp_err_to_name(weather_ret));
    }
```

- [ ] **Step 8: 编译**

Run: `pio run`
Expected: `SUCCESS`。

- [ ] **Step 9: 真机验证（含 gzip 核对）**

1. 在 Web 后台填好地区编号（如 `101280101`）保存。
2. 串口看天气抓取无报错；时钟页右上角天气文字 + 图标更新；预报页三天 日期/天气/温度区间/湿度 正确。
3. **gzip 核对**：若串口显示 JSON 解析失败、或抓到的 buf 是乱码（gzip），说明代理强制压缩 → 走下面"gzip 应急"。否则忽略。

**gzip 应急（仅当上一步发现强制 gzip 时）**：在 `app_http.c` 的 GET 前加 `esp_http_client_set_header(cli, "Accept-Encoding", "identity");`；若仍 gzip，则需引入解压——在 `PRIV_REQUIRES` 加 `zlib`，在 `on_event` 累积后用 `uncompress()` 解到第二缓冲。此为有条件的后续工作，仅在确认强制 gzip 后实施。

- [ ] **Step 10: 提交**

```bash
git add src/app_http.h src/app_http.c src/app_weather.h src/app_weather.c \
        src/CMakeLists.txt src/main.c sdkconfig.esp32-s3-devkitm-1
git commit -m "feat(weather): QWeather now+3d fetch via shared https helper"
```

---

## Task 6: Claude 额度 app_claude（页面活跃 30s）

**Files:**
- Create: `src/app_claude.h`, `src/app_claude.c`
- Modify: `src/CMakeLists.txt`（SRCS 加 `app_claude.c`）
- Modify: `src/main.c`

- [ ] **Step 1: 新建 `src/app_claude.h`**

```c
#ifndef APP_CLAUDE_H
#define APP_CLAUDE_H

#include "esp_err.h"

esp_err_t app_claude_init(void);  // 起任务 + 注册 page4 活跃回调 + 配置观察者

#endif
```

- [ ] **Step 2: 新建 `src/app_claude.c`**

```c
#include "app_claude.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_port.h"
#include "app_config.h"
#include "app_http.h"
#include "app_wifi.h"
#include "ui.h"
#include "ui_data.h"

#define HTTP_BUF 4096
#define POLL_MS 30000

static const char *TAG = "app_claude";
static TaskHandle_t s_task;
static volatile bool s_active;

// ---- 落 UI ----
static char s_daily_cost[40], s_week_cost[40], s_upd[24];
static int s_daily_pct, s_week_pct;

static void usage_async_cb(void *a)
{
    (void)a;
    ui_claude_usage_update(s_daily_cost, s_daily_pct, s_week_cost, s_week_pct, s_upd);
}

static int pct(double used, double limit)
{
    if (limit <= 0) return 0;
    int p = (int)((used / limit) * 100.0 + 0.5);
    if (p < 0) p = 0;
    if (p > 100) p = 100;
    return p;
}

static double jnum(const cJSON *o, const char *k)
{
    const cJSON *it = cJSON_GetObjectItem(o, k);
    return (it && cJSON_IsNumber(it)) ? it->valuedouble : 0.0;
}

static void normalize_domain(const char *in, char *out, size_t cap)
{
    // 去掉协议前缀，统一拼 https://
    const char *p = in;
    if (strncmp(p, "https://", 8) == 0) p += 8;
    else if (strncmp(p, "http://", 7) == 0) p += 7;
    snprintf(out, cap, "https://%s", p);
    size_t n = strlen(out);  // 去掉结尾斜杠
    if (n > 0 && out[n - 1] == '/') out[n - 1] = '\0';
}

static void do_refresh(void)
{
    if (!app_wifi_is_connected()) return;
    app_config_t cfg;
    if (app_config_load(&cfg) != ESP_OK) return;
    if (cfg.claude_domain[0] == '\0' || cfg.claude_appid[0] == '\0') {
        ESP_LOGW(TAG, "claude domain/appid empty, skip");
        return;
    }

    char base[128];
    normalize_domain(cfg.claude_domain, base, sizeof(base));
    char url[160];
    snprintf(url, sizeof(url), "%s/apiStats/api/user-stats", base);
    char body[96];
    snprintf(body, sizeof(body), "{\"apiId\":\"%s\"}", cfg.claude_appid);

    char *buf = malloc(HTTP_BUF);
    if (!buf) return;
    esp_err_t err = app_http_fetch(url, true, NULL, NULL, body, buf, HTTP_BUF, NULL);
    if (err == ESP_OK) {
        cJSON *root = cJSON_Parse(buf);
        const cJSON *data = root ? cJSON_GetObjectItem(root, "data") : NULL;
        const cJSON *limits = data ? cJSON_GetObjectItem(data, "limits") : NULL;
        if (limits) {
            double dLimit = jnum(limits, "dailyCostLimit");
            double dUsed  = jnum(limits, "currentDailyCost");
            double wLimit = jnum(limits, "weeklyOpusCostLimit");
            double wUsed  = jnum(limits, "weeklyOpusCost");
            snprintf(s_daily_cost, sizeof(s_daily_cost), "$%.4f /$%.2f", dUsed, dLimit);
            snprintf(s_week_cost, sizeof(s_week_cost), "$%.4f / $%.2f", wUsed, wLimit);
            s_daily_pct = pct(dUsed, dLimit);
            s_week_pct  = pct(wUsed, wLimit);
            strncpy(s_upd, "刚刚更新", sizeof(s_upd) - 1);
            lvgl_port_lock(); lv_async_call(usage_async_cb, NULL); lvgl_port_unlock();
        }
        cJSON_Delete(root);
    }
    free(buf);
}

static void claude_task(void *arg)
{
    (void)arg;
    while (1) {
        if (!s_active) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  // 页面没开 → 挂起
            continue;
        }
        do_refresh();
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(POLL_MS));  // 30s 或被唤醒
    }
}

// page4 LOADED/UNLOADED + 刷新热区 都走这里（在 LVGL 上下文调用）
static void on_active(bool active)
{
    s_active = active;
    if (s_task) xTaskNotifyGive(s_task);
}

static void on_config_changed(void)
{
    if (s_task) xTaskNotifyGive(s_task);  // 页面开着才会真抓
}

esp_err_t app_claude_init(void)
{
    ui_register_claude_active_cb(on_active);
    app_config_register_observer(on_config_changed);
    BaseType_t ret = xTaskCreate(claude_task, "app_claude", 8192, NULL, 3, &s_task);
    return ret == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
```

- [ ] **Step 3: 改 `src/CMakeLists.txt` SRCS 加 `"app_claude.c"`**

- [ ] **Step 4: 改 `src/main.c` 启动 Claude**

include 加 `#include "app_claude.h"`；在 `app_weather_init()` 之后加：

```c
    esp_err_t claude_ret = app_claude_init();
    if (claude_ret != ESP_OK) {
        ESP_LOGE(TAG, "claude init failed: %s", esp_err_to_name(claude_ret));
    }
```

- [ ] **Step 5: 编译**

Run: `pio run`
Expected: `SUCCESS`。

- [ ] **Step 6: 真机验证**

1. Web 后台填 Claude 中转域名 + appid 保存。
2. 进入 Claude 页（page4）：30s 内出现两条进度条数据（每日 / 每周 Opus），百分比正确；点右上角刷新立即重抓；离开页面后停止抓取（串口不再有 claude 抓取日志）。
3. 域名带不带 `https://`、带不带结尾 `/` 都能正常请求（`normalize_domain` 已处理）。

- [ ] **Step 7: 提交**

```bash
git add src/app_claude.h src/app_claude.c src/CMakeLists.txt src/main.c
git commit -m "feat(claude): usage stats fetch gated by page4 visibility (30s)"
```

---

## 最终联调验证清单（全部 Task 完成后，真机）

- [ ] 重启设备 → page11 设密钥 → 浏览器 `http://<IP>:8080` 登录成功，4 项配置读/存/重启后仍在。
- [ ] 时钟页：时间每秒走动（SNTP）、温湿度来自 AHT20、右上角天气文字+图标来自接口，三者互不覆盖。
- [ ] 预报页：三天数据正确。
- [ ] Claude 页：打开 30s 内有数据、刷新键即时、离开停止。
- [ ] Web 后台保存配置后：天气立即重抓；若 Claude 页正开着也立即重抓。
- [ ] 断网或留空配置：界面保留旧值不崩、串口有 `skip`/`WARN` 日志。

完成后按 `finishing-a-development-branch` 收尾。
```
