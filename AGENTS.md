# AGENTS.md

本仓库唯一维护的 AI/贡献者指南（`CLAUDE.md` 仅指向本文件）。所有回复使用中文。

ESP32-S3 智能桌面终端：480x320 横屏 LVGL v9 界面，功能包括天气/时钟、Claude Code /
Codex 用量监控、主机监控、小智 AI 语音对话（WebSocket + "你好小智"唤醒词）、SD 卡有声书
播放、Web 管理页、节能息屏。曾有 SDL2 PC 模拟器（`sim/`），现在根 `CMakeLists.txt` 已固定
为 ESP-IDF 工程，模拟器在 HEAD 上不可直接构建（部分页面直接调用固件函数）；回归主要靠
`tools/check_*.py` 静态检查脚本和 `tools/test_*.c` 主机端单测。

## 目录结构

- `src/`：固件（ESP-IDF + PlatformIO）。`main.c` 入口，`bsp_*` 板级、`app_*` 服务、
  `lvgl_port.*` LVGL 移植；`src/web/` 为 Web 管理页 HTML。
- `ui/`：平台无关 UI。`ui.c` 导航，`ui_data.h` 数据契约，`ui/pages/ui_page<N>_*.c` 页面，
  `ui/assets/` 生成的图片/字体（勿手改），`lv_port_mem.c` LVGL 独占堆。
- `tools/`：资源生成、静态检查、主机单测、烧录辅助脚本。
- `assets/`、`design.pen` 等 `*.pen`：设计源与参考图。
- `third_party/`、`managed_components/`：依赖目录（不入库，勿改）。`sim/`：已失修的模拟器。

## 构建与烧录

```bash
pio run                          # 编译固件（esp32-s3-devkitm-1, 16MB flash, 8MB OPI PSRAM）
pio run -t upload                # 烧录（端口在 platformio.ini 的 upload_port）
pio device monitor -b 115200     # 串口监视器（烧录前必须关掉，否则端口被占）
python3 tools/gen_assets.py      # 从 assets/ PNG 重新生成图片 C 数组
bash tools/gen_fonts.sh          # 重新生成字体
```

烧录注意：`upload_flags` 用了 `--before=no_reset`，esptool 不会自动复位进下载模式。
烧录失败/设备半砖时，手动按住 BOOT → 点 RST → 松 BOOT 再烧（`tools/reset_esp32.sh`
可辅助复位）。不要加回 `--no-stub`——ROM loader 擦大分区不喂 RTC 看门狗，会中途断流
（"Serial data stream stopped"）。

分区表 `partitions.csv`：factory 14MB + `model` 1MB（spiffs，存 esp-sr 唤醒词模型）。
`tools/platformio_srmodels.py`（extra_script）负责生成并烧写模型分区。flash 很紧：
动态中文文本只允许 `font_ui_11_500` 和 `font_ui_16_500` 两个全集 CJK 字体
（`tools/gen_fonts.sh` 的 `FULL_CJK_FONTS`），换字号要迁移角色并删旧字体。

## 最重要的陷阱：LVGL 配置是双轨的

**固件不读 `lv_conf.h`。** sdkconfig 里 `CONFIG_LV_CONF_SKIP=y`，固件的 LVGL 配置全部
来自 Kconfig（`CONFIG_LV_*`）。仓库根的 `lv_conf.h` 只服务（已失修的）模拟器。改固件的
LVGL 行为要动：

- **sdkconfig** 的 `CONFIG_LV_*` 条目（外科手术式单行编辑，见下节）
- **断言处理**：`lv_assert_handler.h`（仓库根）— 由
  `CONFIG_LV_ASSERT_HANDLER_INCLUDE="../../../../lv_assert_handler.h"` 注入，把断言从
  默认 `while(1)` 改成打印+`abort()`。默认死循环会握着 LVGL 递归锁卡死全部模块，表现为
  黑屏无响应永久变砖。
- **内存分配**：`ui/lv_port_mem.c`（`CONFIG_LV_USE_CUSTOM_MALLOC=y`）— 固件上给 LVGL
  从 PSRAM 取 1.5MB 用 `multi_heap` 自建独占堆（`UI_POOL_BYTES`），与 WiFi/HTTP/opus
  的分配隔离防碎片；池满自动回退共享 PSRAM 堆（退化不崩溃）。模拟器分支走 libc malloc。
- 固件 `CONFIG_LV_USE_LOG` 是关的：`LV_LOG_*` 全部编译为空，别指望 LVGL 日志出现在串口。

## sdkconfig 只做单行手术

改 `sdkconfig.esp32-s3-devkitm-1` 永远用精准的单行增删改，**绝不删掉重新生成**——
会丢 PSRAM/OPI、16MB flash、自定义分区表、唤醒词模型（srmodels 目标消失）等配置。
构建系统自身的规范化重写没问题（会保留显式值）。

## UI 架构（`ui/`，平台无关）

- **导航**（`ui/ui.c`）：屏幕数组 `s_screen[19]`（1 起始，页 1–18）。页 1–10 在
  `ui_init()` 预创建，页 11–18（服务/小智/音量/节能/有声书×3/Codex）首次进入时由
  `ui_screen_get()` 懒创建。`s_parent[]` 编码返回键层级；事件回调里跳页用
  `ui_nav_to_async`（经 `lv_async_call` 推迟，避免在事件处理中途 load screen）。
  新增页面需同步改数组大小、`ui_screen_get()` 的上界和 `s_parent[]`。
- **页面清单**：1 菜单、2 时钟、3 预报、4 Claude Code、5 设置、6 WiFi、7 WiFi 密码、
  8 亮度、9 主机监控、10 网络信息、11 服务、12 小智、13 音量、14 节能、
  15/16/17 有声书列表/详情/播放、18 Codex。
- **数据层**（`ui/ui_data.h`）：业务↔UI 的唯一契约。每页一个 struct + setter
  （`ui_clock_update`、`ui_xiaozhi_append_message` 等）。页面自带演示数据。
- **小智聊天页**（page12）：增量渲染——每条消息只建 4 个对象，历史满
  `XIAOZHI_MESSAGE_MAX`(8) 条时 `drop_oldest_row()` 删最早一条并整体上移，
  **不要**改回 `lv_obj_clean` 全量重建（那是长聊后堆碎片化黑屏的根因）。

## 固件层（`src/`）

`main.c` 开机第一行打印复位原因（`log_reset_reason`），排查偶发重启先看它。
模块前缀：`lvgl_port_*`（LVGL↔esp_lcd，专用 FreeRTOS 任务 + 递归锁）、`bsp_*`
（显示/触摸/背光/音频）、`app_*`（服务）。主要服务：`app_xiaozhi`（WebSocket AI 对话
+ opus 音频）、`app_xiaozhi_wake`（esp-sr WakeNet "你好小智"）、`app_audiobook`
（SDMMC + mp3/aac 解码）、`app_powersave`（PM 锁闸门控制 DFS+light-sleep）、
`app_button`（IO38 息屏/唤醒键、IO1 录音键，50Hz 轮询）、`app_httpd`（Web 管理）、
`app_claude*`/`app_codex*`（用量统计，解析逻辑在 `*_stats.c`）、`app_host_monitor*`
（主机监控）、`app_config`（持久化配置）。

### 并发与锁的铁律

- 十几个模块通过 `lvgl_port_lock()`（递归互斥锁）碰 LVGL；lvgl_task 持锁调
  `lv_timer_handler()` 并订阅了任务看门狗（`ESP_TASK_WDT_PANIC=y`，卡死 5s panic
  重启自愈）。TWDT 的 idle 检查是**故意关掉**的，别开回来——会误杀 WakeNet 推理、
  有声书解码等短时霸占 CPU 的任务。
- **LVGL 上下文禁止直接 WebSocket send**（ABBA 死锁）；小智 ws send 一律有界超时。
- 息屏时 lvgl_task 降到 5Hz 空转排空 timer，不能完全停（`lv_async_call` 会堆积）。

### 内存预算（内部 RAM 极紧）

- 常驻缓冲一律优先 PSRAM（`heap_caps_malloc(MALLOC_CAP_SPIRAM)`）；内部 RAM 被挤会
  导致 websocket/WiFi 任务建不起来（表现为小智"连接中"卡死、录音无反应）。
- 但**碰 flash 读写的任务栈必须在内部 RAM**（cache 关闭窗口 PSRAM 不可访问），如
  `xz_wake`（静态 DRAM 栈 6KB，esp-sr 建议 8KB，再压会栈溢出 panic）。
- 功放 TX DMA 保持 8×512 别加大；LCD 绘制缓冲用 `MALLOC_CAP_DMA|INTERNAL`。
- 内存吃紧的服务在 `app_main` 尽量早 init（晚了会 `ESP_ERR_NO_MEM`）。

### 节能/唤醒链路

`app_powersave` 用两把 PM 锁把 DFS+light-sleep 限定在息屏窗口：亮屏持锁钉死 160MHz，
`enter_low_power` 按序停唤醒词→**断小智 ws**→停时钟刷新→WiFi MAX_MODEM→传感器→
LVGL/面板（1Hz 空转），最后放行低功耗；`exit_low_power` 严格逆序（先钉满速再恢复）。
息屏耗电的历史元凶，改回去任何一条都会显著缩短续航：ws 5s 心跳、按键 50Hz 轮询
（现息屏 8Hz + IO38 GPIO light-sleep 唤醒保响应）、时钟 1Hz 刷新、LVGL 5Hz 空转。
唤醒瞬间刻意错峰削电流（背光 150ms 渐亮、WakeNet 晚 500ms 重建），防电池 brownout。

## 生成产物——不要手改 `ui/assets/`

- **图片**：`tools/gen_assets.py` 从 `assets/` 的 PNG 生成 RGB565A8 C 数组，变量名 =
  PNG 文件名 stem，声明在 `ui/assets/ui_assets.h`。
- **字体**：`tools/gen_fonts.sh` 用 Inter + Noto Sans SC 生成 `font_ui_<size>_<weight>.c`；
  字形子集来自 `tools/glyphs.py`（扫描源码用字）。改界面文案若引入新字符需重新生成。
- 源设计在 `design.pen`，图标由 `gen_icons.py`/`gen_weather_icons.py` 生成。
- 新增 `ui/**.c` 文件后 touch `src/CMakeLists.txt`（它靠 glob 收集源文件，需触发重新
  configure 才能被固件收编）。

## 代码风格

C 代码 4 空格缩进。模块前缀保持一致：`app_*` 服务、`bsp_*` 板级、`lvgl_port_*` LVGL
集成、`ui_page<N>_*` 页面模块。文件内函数与状态优先 `static`，公开声明放在同名 `.h`。

## 测试与诊断

无单元测试框架。改 UI/交互后跑对应的 `tools/check_*.py`（如 `check_page12_xiaozhi.py`、
`check_xiaozhi_wake_word.py`、`check_audiobook.py`——多为源码静态断言）：

```bash
for f in tools/check_*.py; do python3 "$f" || echo "FAIL $f"; done
```

纯逻辑模块有主机端 C 单测（cJSON 取自 PlatformIO 的 ESP-IDF 包）：

```bash
CJ=~/.platformio/packages/framework-espidf/components/json/cJSON
cc -Isrc tools/test_host_monitor_format.c src/app_host_monitor_format.c -o /tmp/t && /tmp/t
cc -Isrc -I$CJ tools/test_claude_stats.c src/app_claude_stats.c $CJ/cJSON.c -lm -o /tmp/t && /tmp/t
cc -Isrc -I$CJ tools/test_codex_stats.c src/app_codex_stats.c src/app_claude_stats.c $CJ/cJSON.c -lm -o /tmp/t && /tmp/t
```

排查运行期问题的固定入口（串口日志）：
- 开机 `=== reset reason = ... ===`：区分 brownout / 看门狗 / panic / 软复位。
- 开机 `lvgl heap: pool=1536KB ok ...`：LVGL 独占堆是否建成；`FAILED` 表示 PSRAM
  给不出连续块，需调小 `UI_POOL_BYTES`。
- `app_xiaozhi` 每 8 条消息打印 `lvgl_pool_free/used/frag`：独占堆水位；出现
  `pool exhausted` 必须上调 `UI_POOL_BYTES`。
- `wake task stack high-water`：低于 1KB 需上调 `WAKE_TASK_STACK_BYTES`。
- 测功耗必须电池供电（USB 供电时 battery_only 模式不息屏）。

## 提交规范

提交信息用 Conventional Commit 风格前缀：`feat:`、`fix:`、`docs:`、`ui(page7):`、
`assets:` 等，主题可用中文简述（如 `fix:修复节能模式下唤醒白屏问题`）。PR 说明改了什么
行为、跑过哪些构建/检查、是否重新生成了资源，界面变化附截图。

## 安全与配置

不要提交本地 Wi-Fi 密码、私有 API key 或机器相关串口（文档默认值除外）。`build/`、
`.pio/`、`*.ppm`、`*.log` 等构建产物不入库（见 `.gitignore`）。
