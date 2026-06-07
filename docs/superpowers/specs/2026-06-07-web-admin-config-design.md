# Web 管理后台 + 联网数据接入 设计文档

日期：2026-06-07
分支：`feat/lvgl-weather-ui`

## 1. 目标

为 ESP32-S3 固件增加一个 Web 管理后台（端口 8080），并把后台保存的配置接入到现有 LVGL 页面，使天气时钟、天气预报、Claude 消耗三类页面显示真实联网数据。

具体包含：

1. 设备端"服务接口"改造为"web管理"（仅设置 Web 后台登录密钥）。
2. Web 后台（登录页 + 设置页），保存 4 项业务配置到设备并持久化。
3. 时间同步（SNTP），让时钟页显示真实时间。
4. 天气数据接入（和风天气 now + 3d）。
5. Claude 中转额度消耗数据接入。
6. 配置变更后相关页面自动拿到最新数据刷新。

主机监控（page9）本期**仅保存其 IP 配置项，不抓取数据**，页面继续用演示数据。

## 2. 关键决策（已与用户确认）

- **线程模型**：方案 B —— 每个数据源一个独立 FreeRTOS 任务（隔离性优先）。
- **Web 鉴权**：每个请求携带密钥，设备比对，无会话 token。
- **Claude 页字段**：接口 4 个值映射到页面两条进度条，"剩余小时/周"等无数据源字段保持原样。
- **时钟页温湿度归属**：大号温度/体感/湿度继续由本地 AHT20 传感器驱动；天气接口**只**更新右上角天气文字与天气图标。
- **时钟页时间**：新增 SNTP 时间同步驱动日期/星期/时间。
- **交付**：单一 spec，实现计划分阶段落地。
- **bg.html 位置**：从根目录移到 `src/web/bg.html`，内嵌进固件。
- **Claude 刷新规则**：仅当 Claude 消耗页（page4）显示时抓取，每 30 秒一次。
- **天气/QWeather 固定项**：API key（`489dfbdf94604d91a79eadc646757b64`）与 base host（`k636x8g66e.re.qweatherapi.com`）写死成宏，仅地区编号可配。

## 3. 模块总览

| 模块 | 类型 | 职责 |
|---|---|---|
| `app_config`（由 `app_service_config` 扩展） | 固件 | 统一 NVS 配置存取 + 变更观察者 |
| `app_httpd` | 固件 | `esp_http_server` 端口 8080，登录/配置接口，内嵌 bg.html |
| `app_time` | 固件 | SNTP 对时 + 1Hz 任务驱动时钟页时间 |
| `app_weather` | 固件 | 抓取 QWeather now+3d，推时钟页天气与预报页 |
| `app_claude` | 固件 | 页面活跃时每 30s 抓取 Claude 额度，推 page4 |
| page5 / page11 / page2 / page3 / page4 | UI | 文案/布局改动 + 新增窄设置器 |

UI→固件 解耦：page4 的活跃状态通过 `ui.h` 暴露的回调注册口转给 `app_claude`，模拟器不注册即空操作，保证 `ui/` 仍可在模拟器编译。

## 4. 配置层 `app_config`

将现有 `src/app_service_config.c/.h` 重命名扩展为 `src/app_config.c/.h`。

### 4.1 数据结构与 NVS

单一 NVS 命名空间 `app_cfg`，字段：

| NVS 键 | 含义 | 谁修改 |
|---|---|---|
| `web_key` | Web 后台登录密钥 | 设备 page11 |
| `weather_region` | 和风天气地区编号 | Web 后台 |
| `claude_domain` | Claude 中转域名 | Web 后台 |
| `claude_appid` | Claude 中转 appid | Web 后台 |
| `host_ip` | 主机监控 IP（本期仅存） | Web 后台 |

```c
typedef struct {
    char web_key[64];
    char weather_region[32];
    char claude_domain[96];
    char claude_appid[64];
    char host_ip[16];
} app_config_t;
```

### 4.2 API

```c
esp_err_t app_config_load(app_config_t *out);
esp_err_t app_config_save(const app_config_t *in);          // Web 后台整体保存 4 字段
esp_err_t app_config_set_web_key(const char *key);          // 设备 page11 单字段保存
void      app_config_register_observer(void (*cb)(void));   // 保存成功后回调
```

- 复用现有 `ensure_nvs()` 逻辑。
- `app_config_save` 不覆盖 `web_key`（Web 后台不改密钥）。
- 保存成功后依次调用已注册的观察者回调，供 `app_weather`/`app_claude` 收到通知。

## 5. 设备端 UI 改动

### 5.1 page5 设置页（`ui_page5_settings.c`）
- 第 3 行主标题 `服务接口` → `web管理`；副标题 `设置服务账号和密码` → `设置web管理密钥`。
- 图标 `icon_settings_service`、跳转目标 `11` 不变。

### 5.2 page11（`ui_page11_service.c`）→ "web管理"页
- 标题 `服务接口` → `web管理`。
- 删除 `ip地址` 输入框及其热区，**仅保留 `密钥` 单输入框**。
- 加载：`app_config_load` 读 `web_key` 回填。
- 保存：`app_config_set_web_key(...)`，状态 label 显示"保存成功/失败"。
- 文件名与导出函数名 `ui_page11_service_*` 保持不变（不动 `ui.c` 数组与导航）。

### 5.3 时钟页 page2（`ui_page2_clock.c`）新增窄设置器
```c
void ui_clock_weather_update(const char *weather_text, weather_icon_t icon); // 仅 l_wx + i_wx
void ui_clock_time_update(const char *date, const char *weekday, const char *time_str); // 仅 l_date/l_week/l_time
```
- 与现有 `ui_clock_sensor_update`（温湿度）三家互不覆盖。
- `ui_clock_update` 整体设置器保留（demo 初始化用）。

### 5.4 预报页 page3
- 沿用现有 `ui_forecast_update`。

### 5.5 Claude 页 page4（`ui_page4_claude.c`）
```c
void ui_claude_usage_update(const char *daily_cost, int daily_pct,
                            const char *week_cost, int week_pct,
                            const char *update_str); // 仅两条进度条 + l_upd
```
- 屏幕 `LV_EVENT_SCREEN_LOADED`/`LV_EVENT_SCREEN_UNLOADED` 调用已注册的活跃回调。
- 右上角 `icon_refresh` 增加热区，触发立即重抓。
- 右侧"剩余小时/周"字段保持现状。

### 5.6 UI 解耦回调（`ui.h` / `ui.c`）
```c
void ui_register_claude_active_cb(void (*cb)(bool active));
```
- page4 LOADED→cb(true)，UNLOADED→cb(false)；未注册时空操作。

## 6. Web 后台 `app_httpd`

- 基于 `esp_http_server`，`config.server_port = 8080`。
- 在 `app_main` 中 WiFi 初始化后启动。
- bg.html 移到 `src/web/bg.html`，`src/CMakeLists.txt` 用 `EMBED_TXTFILES "web/bg.html"` 内嵌。
- JSON 用 IDF 内置 `cJSON`。

### 6.1 接口

| 方法 路径 | 鉴权 | 行为 |
|---|---|---|
| `GET /` | 无 | 返回内嵌 bg.html |
| `POST /api/login` | body `{"key":"..."}` | 比对 `web_key`；对→200 `{ok:true}`；错→401 |
| `GET /api/config` | 头 `X-Web-Key` | 校验后返回 `{weatherRegion,claudeDomain,claudeAppId,hostIp}`（不含 web_key） |
| `POST /api/config` | 头 `X-Web-Key` | 校验后保存 4 字段→NVS，触发观察者，返回 `{ok:true}` |

- 鉴权失败一律 401。
- `web_key` 为空时拒绝登录，返回提示"请先在设备上设置密钥"。
- 请求 body 设上限缓冲，超长截断。

### 6.2 bg.html 改造
- `login()`：`POST /api/login`；成功→把 key 存内存变量→显示设置页→`GET /api/config` 回填 4 输入框。
- `saveSettings()`：`POST /api/config`（带 `X-Web-Key` 头 + JSON body）；按返回弹"保存成功/失败"。
- 删除纯 `localStorage` 逻辑；页面结构与样式不变。

## 7. 时间同步 `app_time`

- WiFi `got_ip` 后启动 SNTP：`esp_netif_sntp_init()`，服务器 `ntp.aliyun.com`（备 `ntp1.aliyun.com`），首次 `esp_netif_sntp_sync_wait()`。
- 时区：`setenv("TZ","CST-8",1); tzset();`。
- 1 秒周期任务：`localtime_r` + 拼接 →
  - 日期 `YYYY年M月D日`、星期 `星期一`～`星期日`、时间 `HH:MM:SS`。
  - 调 `ui_clock_time_update(...)`。
- 全程 `lvgl_port_lock` + `lv_async_call`。
- 对时后内部 RTC 自走时；每小时 SNTP 再校一次。

## 8. 天气任务 `app_weather`

### 8.1 任务循环
```
启动 → 等 got_ip → 抓取 → 解析 → 推UI
ulTaskNotifyTake(超时=1小时)：被通知(got_ip/配置变更)或每小时唤醒 → 重抓
```
- `weather_region` 为空 → 跳过并记日志。

### 8.2 接口（HTTPS，`esp_http_client` + `esp_crt_bundle`）
- now：`GET https://k636x8g66e.re.qweatherapi.com/v7/weather/now?location=<region>`
- 3d：`GET https://k636x8g66e.re.qweatherapi.com/v7/weather/3d?location=<region>`
- 头：`X-QW-Api-Key: 489dfbdf94604d91a79eadc646757b64`
- 先请求 `Accept-Encoding: identity`；若代理仍强制 gzip，内置 miniz 解压兜底。
- 超时 ~10s。

### 8.3 解析与落 UI（cJSON）
- now → `ui_clock_weather_update(now.text, 映射(now.icon))`（仅天气文字 + 图标）。
- 3d.daily[i] →
  - `fxDate` → `MM/DD`
  - 第 1/2/3 天 → `今天/明天/后天`
  - `textDay` → 天气文字
  - `iconDay` → 图标
  - `tempMax/tempMin` → `"x°C / y°C"`
  - `humidity` → `"x%"`
  - 调 `ui_forecast_update`。

### 8.4 QWeather 图标码 → `weather_icon_t` 映射

| QWeather 码 | 枚举 |
|---|---|
| 100, 150 | `WX_SUNNY` |
| 101-103, 151-153 | `WX_PARTLY` |
| 104 | `WX_CLOUDY` |
| 300, 301, 305-318 | `WX_RAIN` |
| 302-304（雷阵雨/冰雹） | `WX_THUNDER` |
| 400-499 | `WX_SNOW` |
| 500-515（雾霾） | `WX_CLOUDY` |
| 其余 | `WX_PARTLY` |

### 8.5 不在本期范围
- 时钟页城市名（now/3d 无此字段）保持原样。
- 时钟页日期/星期/时间由 `app_time` 负责，天气任务不动。

## 9. Claude 任务 `app_claude`

### 9.1 刷新规则
- **仅当 page4 显示时抓取，每 30 秒一次。**
- page4 LOADED → 活跃 + 立即抓一次；UNLOADED → 非活跃停止。

### 9.2 任务循环
```
while(1){
  if(!active)  ulTaskNotifyTake(portMAX_DELAY);   // 页面没开 → 挂起
  else {
    if(wifi已连 && claude_domain/appid 非空) 抓取+解析+推UI;
    ulTaskNotifyTake(30s 超时);                    // 30秒一刷或被事件提前唤醒
  }
}
```

### 9.3 接口（HTTPS）
```
POST https://<claude_domain>/apiStats/api/user-stats
Content-Type: application/json
body: {"apiId":"<claude_appid>"}
```
- 域名取配置 `claude_domain`（规整为 `https://` 前缀），不写死 `crs.lightaibox.com`。
- TLS 用 `esp_crt_bundle`，超时 ~10s。

### 9.4 解析与落 UI
- 每日条：`l_dcost = "$<currentDailyCost> /$<dailyCostLimit>"`，`daily_pct = currentDailyCost/dailyCostLimit*100`。
- 每周 Opus 条：`l_mcost = "$<weeklyOpusCost> / $<weeklyOpusCostLimit>"`，`model_pct = weeklyOpusCost/weeklyOpusCostLimit*100`。
- `l_upd` 显示本地刷新时间。
- 调 `ui_claude_usage_update(...)`；其他字段不动。
- 百分比做 0–100 钳制；除数为 0 时百分比按 0 处理。

## 10. 调度与触发

- `app_wifi.c` 的 `got_ip` 处理：
  - 启动/触发 `app_time` SNTP。
  - `app_weather_notify()` 立即抓天气。
  - 若 page4 正活跃，`app_claude` 自然在其循环内抓取（got_ip 也通知一次）。
- `app_config` 保存成功的观察者回调：通知 `app_weather`、`app_claude`（页面开着则立即用新配置重抓）。
- 周期刷新：天气靠任务 1 小时超时；Claude 靠 30s 超时（仅活跃时）。
- 各任务暴露 `app_weather_notify()` / `app_claude_notify()`（内部 `xTaskNotifyGive`）。

## 11. 错误处理

- 网络/TLS/解析失败：`ESP_LOGW` 记录，**保留上次界面数据**，下一周期重试，不弹错误、不清屏。
- `esp_http_client` 设超时，失败即放弃本轮。
- 配置字段为空 → 跳过对应抓取并记日志。
- `web_key` 为空 → Web 后台拒绝登录并提示先在设备设置密钥。
- NVS 读写失败 → 返回错误码，page11/Web 显示"保存失败"。
- HTTP body 限缓冲上限，超长截断防内存爆。

## 12. 测试

本仓库无单元测试框架；天气/Claude/Web 依赖真实网络，模拟器无法验证联网逻辑。

- **模拟器可验证**：page5 文案、page11 单字段布局。用 `cmp_shot.py` 跑 page5/page11 截图回归（先 `git show HEAD:CMakeLists.txt` 恢复 sim 版 CMakeLists）。
- **固件编译**：`pio run` 通过。
- **真机验证清单**：
  1. 串口看 SNTP 对时成功、时钟页时间走动。
  2. 串口看 now/3d 抓取与解析日志；时钟页天气图标/文字、预报页三天数据正确。
  3. 浏览器开 `http://<设备IP>:8080`：错误密钥被拒、正确密钥登录、读到现有配置、改配置保存成功。
  4. 保存后天气页在下次周期/立即刷新；打开 page4 在 30s 内出现 Claude 数据，关闭后停止抓取。
  5. 断网/错配置不崩，保留旧数据。
  6. 重启后配置仍在（NVS 持久化）。

## 13. 分阶段实现

1. **配置层**：`app_service_config`→`app_config`（5 字段 + 观察者）；page5 文案、page11 单密钥字段。
2. **Web 后台**：bg.html 移 `src/web/`、前端改造、`app_httpd` 三接口、内嵌编译。
3. **时间同步**：`app_time`（SNTP + 1Hz 任务 + `ui_clock_time_update`）。
4. **天气**：`app_weather`（now+3d、TLS、gzip 兜底、图标映射、`ui_clock_weather_update`/`ui_forecast_update`）。
5. **Claude**：`app_claude`（30s/页面活跃、`ui_claude_usage_update`、page4 回调钩子 + 刷新热区）。
6. **接线与联调**：got_ip/配置变更通知、`main.c` 启动各模块、真机验证清单。

每阶段可独立编译与验证。
