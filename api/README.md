# hostmon — 主机监控 API

hostmon 是给 ESP32 天气屏「主机监控」页面使用的跨平台主机指标 HTTP 服务。它使用 Go + Gin +
gopsutil 构建，支持 macOS / Linux / Windows，不做鉴权。

## 运行

```bash
cd api
go run .                            # 监听 0.0.0.0:9105，每 1s 采样一次
go run . --addr 0.0.0.0:8080        # 自定义监听地址
go run . --interval 2s              # 自定义采样间隔
go run . --net-iface en0            # 只统计指定网卡，macOS 常见 Wi-Fi 为 en0/en1
HOSTMON_ADDR=0.0.0.0:9000 go run .  # 通过环境变量设置地址
HOSTMON_NET_IFACE=en0 go run .      # 通过环境变量设置统计网卡
```

监听地址优先级：`--addr` > `HOSTMON_ADDR` > 默认值 `0.0.0.0:9105`。
网卡选择优先级：`--net-iface` > `HOSTMON_NET_IFACE` > 自动选择。自动选择会跳过回环、Docker、VPN、虚拟机、桥接等常见虚拟接口，并在剩余接口中选当前流量最大的单个接口。若要和电脑监控软件更接近，建议显式指定正在联网的主网卡。

常用查看网卡名命令：

```bash
ifconfig                 # macOS / Linux
ip link                  # Linux
netsh interface show interface  # Windows
```

## 端点

- `GET /api/metrics`：返回完整指标快照
- `GET /healthz`：返回 `{"status":"ok"}`

`/api/metrics` 返回示例：

```json
{
  "cpu": { "percent": 35.2, "ghz": 2.11 },
  "memory": { "percent": 62.0, "used_bytes": 10522669056, "total_bytes": 17179869184 },
  "disk": { "percent": 48.0, "used_bytes": 274877906944, "total_bytes": 549755813888, "path": "/" },
  "network": { "up_mbps": 12.5, "down_mbps": 38.6, "iface": "en0" },
  "uptime_seconds": 477360,
  "collected_at": 1749567600
}
```

所有值都是原始数字，固件侧负责格式化为 `9.8 / 16 GB`、`↑ 12.5 Mbps`、
`5 天 12 小时 36 分` 等页面文本。平台无法报告 CPU 主频时，`cpu.ghz` 为 0；`disk.path`
在 Unix 系统为 `/`，在 Windows 为 `C:\`。`network.iface` 表示本次网络速率统计使用的接口名；ESP32 固件会忽略它，只使用 `up_mbps` / `down_mbps`。

## 构建 / 交叉编译

```bash
go build -o hostmon .                                   # 当前平台
GOOS=linux   GOARCH=amd64 go build -o hostmon-linux .
GOOS=windows GOARCH=amd64 go build -o hostmon.exe .
GOOS=darwin  GOARCH=arm64 go build -o hostmon-mac-arm .
```

## 测试

```bash
go test ./...
```
