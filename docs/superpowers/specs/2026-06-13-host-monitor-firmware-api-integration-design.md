# 主机监控页对接远程 API 设计文档

- 日期: 2026-06-13
- 状态: 已批准（设计阶段）
- 目标读者: 固件实现者

## 1. 背景与目标

项目中「主机监控」页面（`ui/pages/ui_page9_host.c`）目前使用演示数据展示 CPU、内存、磁盘、网络速率和运行时间。主机监控 API 服务已经在仓库 `api/` 中实现，提供 `GET /api/metrics` 返回真实主机指标。

本任务要在 ESP32 固件侧接入真实接口数据。远程 API 地址由 Web 管理 H5 的“主机监控地址”设置项保存，保存内容为服务 base URL，例如：

```text
http://192.168.1.100:9105
```

固件负责自动拼接 `/api/metrics`，最终请求：

```text
http://192.168.1.100:9105/api/metrics
```

本任务不修改页面布局，不新增鉴权，不改变主机监控 API 服务端契约。

## 2. 已确认决策

| 决策点 | 选择 | 理由 |
|--------|------|------|
| H5 保存内容 | 服务 base URL | 与当前 H5 占位符一致，方便后续扩展服务端端点 |
| 固件请求路径 | 自动拼接 `/api/metrics` | 避免用户在 H5 中填写完整接口路径导致配置不统一 |
| 刷新模式 | 页面激活轮询 | 省电、省请求，符合主机监控页面“打开时实时”的使用方式 |
| 模块位置 | 新增 `src/app_host_monitor.c/.h` | 网络和 JSON 解析不进入 UI 层，沿用 `app_claude.c` 的任务模式 |
| UI 更新 | `lv_async_call` + `ui_host_update()` | 保持 LVGL 线程安全 |
| 错误策略 | 保留上次成功数据 | 单次 HTTP/JSON 失败不清空页面，避免闪烁和误导 |

## 3. 数据源与配置

当前 H5 已通过 `/api/config` 读写 `hostIp` 字段，后端保存到 `app_config_t.host_ip`。现有字段容量为 `char host_ip[16]`，只能容纳 IPv4 地址，无法容纳 `http://192.168.1.100:9105` 这类 base URL。

实现时需要将 `host_ip` 容量扩大，例如：

```c
char host_ip[128];
```

字段名称保持不变，避免影响 H5 既有 JSON 契约：

```json
{
  "hostIp": "http://192.168.1.100:9105"
}
```

固件侧读取后做轻量规范化：

- 空字符串：视为未配置，跳过刷新。
- 末尾 `/`：去掉，避免生成双斜杠。
- 不自动补协议：要求 H5 中保存 `http://` 或 `https://` 开头的 base URL。主机监控服务默认是 HTTP，常用值为 `http://<ip>:9105`。

## 4. 固件模块设计

新增模块：

```text
src/app_host_monitor.h
src/app_host_monitor.c
```

对外接口：

```c
esp_err_t app_host_monitor_init(void);
void app_host_monitor_notify(void);
```

内部职责：

- 注册 page9 活跃状态回调。
- 注册 Wi-Fi 连接观察者。
- 注册配置保存观察者。
- 创建后台 FreeRTOS 任务。
- 页面打开时立即刷新，并按固定间隔轮询。
- 页面关闭后挂起，只响应显式唤醒。
- 调用 `app_http_fetch()` 请求 `/api/metrics`。
- 解析 JSON 并格式化为 `host_monitor_t`。
- 通过 `lv_async_call` 在 LVGL 上下文调用 `ui_host_update()`。

建议轮询间隔：

```c
#define POLL_MS 2000
```

主机监控数据比 Claude 用量更实时，但 ESP32 不需要每秒请求；2 秒足够页面感知实时变化，也能降低网络和主机服务压力。

## 5. UI 页面交互

`ui/pages/ui_page9_host.c` 保持布局不变，只补充行为：

- `LV_EVENT_SCREEN_LOADED`：通知固件 page9 已打开。
- `LV_EVENT_SCREEN_UNLOADED`：通知固件 page9 已关闭。
- 右上角刷新图标热区：触发立即刷新。

需要在 `ui/ui.h` 和 `ui/ui.c` 中增加与 Claude 页一致的注册/通知接口：

```c
void ui_register_host_active_cb(void (*cb)(bool active));
void ui_host_active_notify(bool active);
```

刷新图标点击复用 `ui_host_active_notify(true)`，让后台任务立即拉取一次。

页面初始值可保留当前演示结构，但应改为“等待数据”的中性显示，例如：

```text
CPU: 0% / -- GHz
内存: 0% / -- / -- GB
磁盘: 0% / -- / -- GB
网络: ↑ 0.0 Mbps / ↓ 0.0 Mbps
运行时间：--
```

## 6. API 契约与字段映射

主机监控 API 返回：

```json
{
  "cpu": { "percent": 35.2, "ghz": 2.11 },
  "memory": { "percent": 62.0, "used_bytes": 10522669056, "total_bytes": 17179869184 },
  "disk": { "percent": 48.0, "used_bytes": 274877906944, "total_bytes": 549755813888, "path": "/" },
  "network": { "up_mbps": 12.5, "down_mbps": 38.6 },
  "uptime_seconds": 477360,
  "collected_at": 1749567600
}
```

映射到 `host_monitor_t`：

| JSON 字段 | UI 字段 | 格式 |
|-----------|---------|------|
| `cpu.percent` | `cpu_pct` | 四舍五入并限制到 0-100 |
| `cpu.ghz` | `cpu_sub` | `2.1 GHz`；为 0 时显示 `-- GHz` |
| `memory.percent` | `mem_pct` | 四舍五入并限制到 0-100 |
| `memory.used_bytes` / `total_bytes` | `mem_sub` | `9.8 / 16 GB` |
| `disk.percent` | `disk_pct` | 四舍五入并限制到 0-100 |
| `disk.used_bytes` / `total_bytes` | `disk_sub` | `256 / 512 GB` |
| `network.up_mbps` | `up_speed` | `↑ 12.5 Mbps` |
| `network.down_mbps` | `down_speed` | `↓ 38.6 Mbps` |
| `uptime_seconds` | `uptime` | `运行时间：X 天 X 小时 X 分钟` |

字节格式化使用十进制 GB：

```text
GB = bytes / 1_000_000_000
```

小于 10GB 可保留 1 位小数；大于等于 10GB 显示整数，适配当前页面短文本宽度。

## 7. 错误处理

- Wi-Fi 未连接：跳过刷新，等待 Wi-Fi 观察者唤醒。
- `hostIp` 未配置：跳过刷新并记录日志。
- URL 过长：跳过刷新并记录日志。
- HTTP 非 200 或请求失败：保留上次成功 UI 数据。
- JSON 解析失败或关键对象缺失：保留上次成功 UI 数据。
- 单个数值缺失：该字段使用 0 或 `--`，但只有整体解析可用时才推送 UI。
- 配置变化：立即唤醒后台任务，使用新 base URL 刷新。

## 8. 测试与验证

实现时优先把纯格式化逻辑拆成可测试函数，例如：

- 百分比四舍五入和 0-100 限制。
- bytes → GB 文本。
- Mbps 文本。
- uptime 秒数 → 中文运行时间。
- base URL → metrics URL。

如果当前固件侧没有完整单测框架，可用最小 C 测试程序或 simulator 构建验证纯函数。最终验收至少包含：

```bash
pio run
```

若改动影响 simulator 构建，也运行：

```bash
cmake -B build && cmake --build build -j
```

手动验证：

1. 启动主机监控 API 服务。
2. H5 保存 `http://<host-ip>:9105`。
3. ESP32 连接同一网络。
4. 打开「主机监控」页面，确认 2 秒左右刷新为真实数据。
5. 点击右上角刷新图标，确认立即刷新。
6. 修改 H5 地址后保存，确认固件使用新地址。

## 9. 不在本任务范围

- 主机监控 API 服务端改造。
- Web 管理页面新增高级校验或连通性测试按钮。
- HTTPS 证书配置体验优化。
- 页面视觉布局调整。
- 历史曲线、缓存持久化、Prometheus 等扩展能力。
