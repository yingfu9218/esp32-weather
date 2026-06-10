# 主机监控 API 设计文档

- 日期: 2026-06-10
- 状态: 已批准（设计阶段）
- 目标读者: 实现者（下一步生成实现计划）

## 1. 背景与目标

固件中的「主机监控」页面（`ui/pages/ui_page9_host.c`，对应 `主机监控页.png`）展示一台主机的实时
运行指标：CPU、内存、磁盘、网络上下行速率、运行时间。目前页面使用 `ui_data.h` 里 `host_monitor_t`
的演示数据，没有真实数据来源。

本项目在仓库根目录新建 `api/` 目录，使用 **Go + Gin** 实现一个跨平台（macOS / Linux / Windows）
的主机监控 HTTP 接口，供 ESP32 固件拉取真实数据。**接口不需要鉴权。**

### 页面需要的数据（来自 `主机监控页.png`）

| 区块 | 页面内容示例 | 含义 |
|------|--------------|------|
| CPU | 环形 35% / `2.1 GHz` | 占用百分比 + 主频 |
| 内存 (Memory) | 环形 62% / `9.8 / 16 GB` | 占用百分比 + 已用/总量 |
| 磁盘 (Disk) | 环形 48% / `256 / 512 GB` | 占用百分比 + 已用/总量 |
| 网络 (Network) | `↑ 12.5 Mbps` / `↓ 38.6 Mbps` | 上行/下行速率 |
| 运行时间 (Uptime) | `5 天 12 小时 36 分` | 系统已运行时长 |

`ui_data.h` 中既有的契约（实现时保持兼容）：

```c
typedef struct {
    int cpu_pct;  char cpu_sub[24];
    int mem_pct;  char mem_sub[24];
    int disk_pct; char disk_sub[24];
    char up_speed[16];
    char down_speed[16];
    char uptime[64];
} host_monitor_t;
```

## 2. 已确认的设计决策

| 决策点 | 选择 | 理由 |
|--------|------|------|
| 采集库 | `shirou/gopsutil/v4` | Go 跨平台主机指标事实标准，一套 API 三平台，编译期自动选实现 |
| 网络速率 | 服务端采样速率 | API 内部维护上次采样值，直接返回即时 Mbps，固件零计算 |
| 返回格式 | 原始数值 | 返回 percent / bytes / ghz 等裸数字，固件负责格式化文字 |
| 端点结构 | 单一聚合端点 | `GET /api/metrics` 一次返回全部，页面一次请求拿全 |
| 磁盘范围 | 主/根分区 | Linux/Mac=`/`，Windows=`C:\`，最贴近页面单一数字 |
| 监听配置 | `0.0.0.0:9105` | 跨网可访问，避开常用 8080/9090；可被参数/环境变量覆盖 |
| 鉴权 | 无 | 按需求明确不需要 |

## 3. 架构与数据流

```
api/  (独立 Go module, gopsutil/v4 + gin)

  Sampler goroutine  ──每 1s 写(RWMutex)──▶  Snapshot 缓存
   - cpu.Percent(0)                              │ 读
   - 网卡字节差值 → Mbps                          ▼
   - mem/disk/uptime/freq                   Gin handler
                                            GET /api/metrics
                                                  │
                                            ESP32 固件
```

- 后台 goroutine 每 `interval`（默认 1s）刷新一次**完整快照**，写入受 `sync.RWMutex` 保护的缓存。
- HTTP handler 只做纯读，返回缓存快照 → 响应极快、永不因采集阻塞。
- 所有"需要两次采样求差值"的逻辑（CPU% 自上次的占用、网络字节差值）集中在采样器，请求侧无状态。

## 4. 接口契约

### `GET /api/metrics` → 200 OK

```json
{
  "cpu":     { "percent": 35.2, "ghz": 2.11 },
  "memory":  { "percent": 62.0, "used_bytes": 10522669056, "total_bytes": 17179869184 },
  "disk":    { "percent": 48.0, "used_bytes": 274877906944, "total_bytes": 549755813888, "path": "/" },
  "network": { "up_mbps": 12.5, "down_mbps": 38.6 },
  "uptime_seconds": 477360,
  "collected_at": 1749567600
}
```

字段说明：

- `cpu.percent` — 0–100，整体 CPU 占用。
- `cpu.ghz` — 主频，单位 GHz。Apple Silicon 等平台若取不到则为 `0`，固件可隐藏该行。
- `memory.used_bytes` / `total_bytes` — 字节。固件格式化为 `9.8 / 16 GB`。
- `disk.used_bytes` / `total_bytes` — 根分区字节。`path` 标明统计的挂载点。
- `network.up_mbps` / `down_mbps` — 兆比特每秒（Mbps），由字节差值 × 8 / dt / 1e6 得出。
- `uptime_seconds` — 系统已运行秒数。固件格式化为 `X 天 X 小时 X 分`。
- `collected_at` — 该快照生成时的 Unix 时间戳（秒），便于固件判断数据新鲜度。

### `GET /healthz` → 200 OK

```json
{ "status": "ok" }
```

存活探针，不依赖任何采集结果。

### 字段 → 页面映射

| JSON | 页面/`host_monitor_t` |
|------|------------------------|
| `cpu.percent` | `cpu_pct` 环形 35% |
| `cpu.ghz` | `cpu_sub` = `"2.1 GHz"` |
| `memory.percent` | `mem_pct` |
| `memory.used/total_bytes` | `mem_sub` = `"9.8 / 16 GB"` |
| `disk.percent` | `disk_pct` |
| `disk.used/total_bytes` | `disk_sub` = `"256 / 512 GB"` |
| `network.up_mbps` | `up_speed` = `"↑ 12.5 Mbps"` |
| `network.down_mbps` | `down_speed` = `"↓ 38.6 Mbps"` |
| `uptime_seconds` | `uptime` = `"5 天 12 小时 36 分"` |

> 注：bytes→GB 的格式化、Mbps 文字拼接、uptime 拆分均在**固件侧**完成，不在本 API 范围内。
> 本文档只定义 API 的 JSON 契约；固件接入是后续独立任务。

## 5. 跨平台采集（gopsutil/v4）

| 指标 | 调用 | 平台注意 |
|------|------|----------|
| CPU% | `cpu.Percent(0, false)` | 采样器每秒调一次，返回自上次调用以来的整体占用；只能由采样器单点调用 |
| CPU 频率 | `cpu.Info()[0].Mhz / 1000` | Apple Silicon 可能为 0 → `ghz=0` |
| 内存 | `mem.VirtualMemory()` | `.UsedPercent` / `.Used` / `.Total` |
| 磁盘 | `disk.Usage(rootPath)` | rootPath：非 Windows=`/`，Windows=`C:\`（用 `runtime.GOOS` 选） |
| 网络 | `net.IOCounters(false)` | 聚合所有网卡的 `BytesSent`/`BytesRecv`，与上次快照求差 |
| 运行时间 | `host.Uptime()` | 返回秒 |

### 网速计算（纯函数，可单测）

```
mbps = (bytes_now - bytes_prev) * 8 / dt_seconds / 1_000_000
```

- 首次采样无 prev → 上下行速率为 0。
- 计数器回绕/重启（`bytes_now < bytes_prev`）→ 该次速率按 0 处理，不出现负值。
- `dt_seconds <= 0` → 返回 0（防御除零）。

## 6. 配置与错误处理

- 监听地址默认 `0.0.0.0:9105`。优先级：命令行 `--addr` > 环境变量 `HOSTMON_ADDR` > 默认值。
- 采样间隔默认 `1s`，命令行 `--interval`（Go duration，如 `2s`）可覆盖。
- 单项采集失败：采样器记录日志（标准 `log`）并**保留上次成功值**；从未成功的字段为 0。
- `/api/metrics` 始终返回 200，单点采集故障不影响整体响应。
- 服务端解析参数失败（如非法 duration）→ 启动时 `log.Fatal` 并打印用法。

## 7. 工程结构

```
api/
  go.mod
  go.sum
  main.go                      # flag/env 解析、启动采样器、注册路由、启动 gin
  internal/collector/
    collector.go               # Snapshot 结构、Sampler(goroutine + RWMutex)、Start/Get
    rate.go                    # 纯函数：bytesDelta + dt → Mbps
    rate_test.go               # 网速差值单测（含回绕、除零、首次）
  internal/httpapi/
    handler.go                 # NewRouter(*collector.Sampler) → *gin.Engine；/api/metrics、/healthz
    handler_test.go            # httptest 验证 JSON 形状与字段
  README.md                    # 构建/运行/三平台交叉编译说明
```

- module path 固定为 `hostmon`（`go mod init hostmon`），内部包以 `hostmon/internal/...` 引用。
- Gin 以 release 模式运行（`gin.SetMode(gin.ReleaseMode)`），避免调试日志噪音。

## 8. 测试策略

与主仓库的视觉回归不同，本 Go module 用 Go 内置 `testing`，按 **TDD** 先写测试：

- `rate_test.go` — 网速纯函数：正常差值、首次（prev 为空）、计数器回绕、`dt<=0` 边界。
- `handler_test.go` — 用 `net/http/httptest` 打 `GET /api/metrics`，断言：
  - 状态码 200、`Content-Type` 为 JSON；
  - JSON 含全部约定字段且类型正确（注入一个假的 Snapshot，不依赖真实硬件）。
- 采集器对真实硬件的调用不强制单测（依赖运行环境），但 `Sampler` 设计成可注入快照以便 handler 测试。

### 验收标准

- `go test ./...` 全绿。
- `go build` 在 macOS / Linux / Windows 三平台成功（README 给出 `GOOS`/`GOARCH` 交叉编译命令）。
- 本机 `curl http://localhost:9105/api/metrics` 返回包含全部字段的合理数值。
- `curl http://localhost:9105/healthz` 返回 `{"status":"ok"}`。

## 9. 明确不在范围内（YAGNI）

- 鉴权 / TLS / 限流。
- 历史数据存储、时序数据库、Prometheus 导出格式。
- 多磁盘/分区聚合、按进程指标、温度/电池等扩展指标。
- 固件侧接入代码（拉取、格式化、`ui_host_update` 调用）—— 后续独立任务。
- 跨域 CORS（消费者是 ESP32 HTTP 客户端，非浏览器，不涉及）。
