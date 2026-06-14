# 主机监控页对接远程 API Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 将 LVGL「主机监控」页面接入 Web 管理 H5 保存的主机监控 API base URL，并实时显示远程 `/api/metrics` 数据。

**Architecture:** 新增一个纯 C 格式化模块负责 URL 拼接、百分比/GB/Mbps/uptime 文本格式化，并用本机 `cc` 测试先验证。新增 `app_host_monitor` ESP32 后台任务沿用 `app_claude` 的页面激活轮询模式：page9 打开时请求 API，解析 JSON 后通过 `lv_async_call` 更新 `ui_host_update()`。

**Tech Stack:** ESP-IDF C、FreeRTOS、LVGL v9、`esp_http_client` 包装层 `app_http_fetch()`、cJSON、本机 `cc` 测试。

---

## File Structure

```text
src/app_host_monitor_format.h       # 纯 C 格式化/URL 工具，无 ESP-IDF 依赖
src/app_host_monitor_format.c       # 纯 C 实现
tools/test_host_monitor_format.c    # 本机单测程序
src/app_host_monitor.h              # app_host_monitor 初始化/唤醒接口
src/app_host_monitor.c              # ESP32 后台任务、HTTP、JSON、LVGL 异步更新
src/app_config.h                    # 扩大 host_ip 字段容量
ui/ui.h / ui/ui.c                   # page9 active 回调注册与通知
ui/pages/ui_page9_host.c            # page9 loaded/unloaded/刷新热区与中性初始值
src/main.c                          # 初始化 app_host_monitor
src/CMakeLists.txt                  # 编入新增源文件
```

---

### Task 1: 纯格式化工具（TDD）

**Files:**
- Create: `src/app_host_monitor_format.h`
- Create: `src/app_host_monitor_format.c`
- Create: `tools/test_host_monitor_format.c`

- [ ] **Step 1: Write the failing test**

创建 `tools/test_host_monitor_format.c`，覆盖 URL 拼接、百分比、GB、Mbps、uptime：

```c
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_host_monitor_format.h"

#define CHECK_STR(got, want) do { \
    if (strcmp((got), (want)) != 0) { \
        fprintf(stderr, "%s:%d got '%s', want '%s'\n", __FILE__, __LINE__, (got), (want)); \
        return 1; \
    } \
} while (0)

#define CHECK_INT(got, want) do { \
    if ((got) != (want)) { \
        fprintf(stderr, "%s:%d got %d, want %d\n", __FILE__, __LINE__, (got), (want)); \
        return 1; \
    } \
} while (0)

int main(void)
{
    char b[128];

    CHECK_INT(host_monitor_metrics_url("http://192.168.1.100:9105", b, sizeof(b)), 1);
    CHECK_STR(b, "http://192.168.1.100:9105/api/metrics");
    CHECK_INT(host_monitor_metrics_url("http://192.168.1.100:9105/", b, sizeof(b)), 1);
    CHECK_STR(b, "http://192.168.1.100:9105/api/metrics");
    CHECK_INT(host_monitor_metrics_url("", b, sizeof(b)), 0);
    CHECK_INT(host_monitor_metrics_url("192.168.1.100:9105", b, sizeof(b)), 0);

    CHECK_INT(host_monitor_pct(35.2), 35);
    CHECK_INT(host_monitor_pct(35.6), 36);
    CHECK_INT(host_monitor_pct(-3.0), 0);
    CHECK_INT(host_monitor_pct(120.0), 100);

    host_monitor_format_ghz(b, sizeof(b), 2.11);
    CHECK_STR(b, "2.1 GHz");
    host_monitor_format_ghz(b, sizeof(b), 0.0);
    CHECK_STR(b, "-- GHz");

    host_monitor_format_gb(b, sizeof(b), 9800000000ULL, 16000000000ULL);
    CHECK_STR(b, "9.8 / 16 GB");
    host_monitor_format_gb(b, sizeof(b), 256000000000ULL, 512000000000ULL);
    CHECK_STR(b, "256 / 512 GB");

    host_monitor_format_mbps(b, sizeof(b), "↑", 12.46);
    CHECK_STR(b, "↑ 12.5 Mbps");
    host_monitor_format_mbps(b, sizeof(b), "↓", 0.0);
    CHECK_STR(b, "↓ 0.0 Mbps");

    host_monitor_format_uptime(b, sizeof(b), 477360);
    CHECK_STR(b, "运行时间：5 天 12 小时 36 分钟");
    host_monitor_format_uptime(b, sizeof(b), 59);
    CHECK_STR(b, "运行时间：0 天 0 小时 0 分钟");

    return 0;
}
```

- [ ] **Step 2: Run test to verify it fails**

Run:

```bash
cc -std=c11 -Wall -Wextra -Isrc tools/test_host_monitor_format.c src/app_host_monitor_format.c -o /tmp/test_host_monitor_format && /tmp/test_host_monitor_format
```

Expected: FAIL，文件或函数未定义。

- [ ] **Step 3: Write minimal implementation**

创建 `src/app_host_monitor_format.h/.c`，实现测试覆盖的纯函数。

- [ ] **Step 4: Run test to verify it passes**

Run:

```bash
cc -std=c11 -Wall -Wextra -Isrc tools/test_host_monitor_format.c src/app_host_monitor_format.c -o /tmp/test_host_monitor_format && /tmp/test_host_monitor_format
```

Expected: exit 0，无输出。

---

### Task 2: ESP32 后台任务与 JSON 接入

**Files:**
- Create: `src/app_host_monitor.h`
- Create: `src/app_host_monitor.c`
- Modify: `src/app_config.h`

- [ ] **Step 1: Add module interface and expand config URL capacity**

新增 `app_host_monitor_init()` / `app_host_monitor_notify()`，并将 `app_config_t.host_ip` 从 16 扩大到 128。

- [ ] **Step 2: Implement fetch task**

实现后台任务：页面未激活时挂起；页面激活时立即刷新并每 2 秒轮询；配置变化和 Wi-Fi 连接时唤醒。

- [ ] **Step 3: Implement JSON parse and UI push**

解析 hostmon JSON，填充 `host_monitor_t`，使用 `lv_async_call` 调用 `ui_host_update()`。

---

### Task 3: UI 页面激活回调与刷新热区

**Files:**
- Modify: `ui/ui.h`
- Modify: `ui/ui.c`
- Modify: `ui/pages/ui_page9_host.c`

- [ ] **Step 1: Add page9 active callback API**

新增 `ui_register_host_active_cb()` 与 `ui_host_active_notify()`。

- [ ] **Step 2: Wire page9 screen events**

在 page9 添加 `LV_EVENT_SCREEN_LOADED` / `LV_EVENT_SCREEN_UNLOADED`，通知后台任务页面活跃状态。

- [ ] **Step 3: Wire refresh icon hotzone and neutral initial data**

右上角刷新图标点击触发立即刷新；初始 UI 改为等待数据的中性显示。

---

### Task 4: Build integration

**Files:**
- Modify: `src/main.c`
- Modify: `src/CMakeLists.txt`

- [ ] **Step 1: Add sources to ESP-IDF component**

在 `src/CMakeLists.txt` 中加入 `app_host_monitor.c` 与 `app_host_monitor_format.c`。

- [ ] **Step 2: Initialize host monitor app**

在 `src/main.c` include `app_host_monitor.h`，并调用 `app_host_monitor_init()`。

- [ ] **Step 3: Verify firmware build**

Run:

```bash
pio run
```

Expected: build succeeds.

---

## Self-Review

- Spec coverage: base URL 保存、固件拼 `/api/metrics`、page9 激活轮询、刷新热区、配置容量扩大、错误保留上次 UI、格式化规则均有任务覆盖。
- Placeholder scan: 无 TBD/TODO/占位步骤。
- Type consistency: `app_host_monitor_init`、`app_host_monitor_notify`、`ui_register_host_active_cb`、`ui_host_active_notify`、`host_monitor_*` 命名在各任务中一致。
