# LVGL 天气时钟 UI 工程 — 设计规格 (Design Spec)

- 日期: 2026-06-06
- 目标框架: LVGL v9.x
- 屏幕: 480×320 横屏, 色深 16-bit (RGB565, 与 ESP32-S3 屏一致)
- 当前阶段: PC 端 SDL2 模拟器验证; 后续迁移 ESP32-S3 / PlatformIO
- 唯一权威数据源: `design.pen` (Pencil v2.13). `preview.png` / `assets/preview_page_*.png` 仅用于视觉校验。

## 1. 总览与原则

从 `design.pen` 解析出 **10 个页面**, 均 480×320, 底色 `#010814FF`。每页采用统一图层模型:

```
背景层 (静态图片 或 矢量面板)
  └─ 图标层 (PNG 图片资源, lv_image)
       └─ 文本层 (lv_label, Inter+中文混合字体)
            └─ 数据控件层 (仅页4/8/9: lv_arc / lv_bar / lv_slider)
```

硬约束:
- 坐标 / 宽高 / 字号 / 颜色 100% 取自 `design.pen`, 误差 ≤ 2px。禁止自行调整布局或美化。
- 所有 icon / logo / 复杂图形 一律使用已导出的 PNG → 编译为 LVGL C 数组, 不用代码重画。
- 所有动态数据通过结构体接口注入, 零硬编码。
- 仅依赖 LVGL + SDL2 (PC 阶段)。无 Qt/GTK/Electron/OpenGL 高级特性。

## 2. 页面清单与背景策略

| # | 页面 | 背景策略 | 备注 |
|---|------|---------|------|
| 1 | 菜单首页 | `background.png` + 暗化蒙层 `#00000024` + `static_page_1.png` | 5 个功能入口 |
| 2 | 天气时钟 | `background.png` + 蒙层 + `static_page_2.png` | |
| 3 | 天气预报 | **纯矢量面板** (圆角矩形 fill `#051628FF` / stroke `#1D3D5DAA`) | 静态图曾"脏", 已改矢量 |
| 4 | Claude 消耗 | `static_page_4.png` | |
| 5 | 设置页 | `static_page_5.png` | |
| 6 | WiFi 设置 | **纯矢量面板** | |
| 7 | WiFi 密码 | **纯矢量面板** | |
| 8 | 屏幕亮度 | **纯矢量面板** | |
| 9 | 主机监控 | `static_page_9.png` | |
| 10 | 网络信息 | `static_page_10.png` | |

> 背景策略沿用现有 `design.pen` 现状 (经 `render_pen.py` 验证): 页 1/2/4/5/9/10 用干净静态背景图, 页 3/6/7/8 用矢量面板。详见记忆 `pen-static-bg-pitfall`。

## 3. 导航模型 (全可点击)

层级式导航, 每个页面持有一个 **parent 目标**; 左上角 `返回` icon 加载 parent。

```
page1 菜单首页
 ├─ p2 天气时钟      back → p1
 ├─ p3 天气预报      back → p1
 ├─ p4 Claude 消耗   back → p1
 ├─ p9 主机监控      back → p1
 └─ p5 设置页        back → p1
     ├─ p6 WiFi 设置   back → p5
     │   └─ p7 WiFi 密码  back → p6
     ├─ p8 屏幕亮度   back → p5
     ├─ p10 网络信息  back → p5
     └─ 关于设备 (design.pen 无对应页 → 点击暂不响应)
```

- page1 的 5 个入口热区 (`入口：*` 节点) 绑定 `LV_EVENT_CLICKED` → `lv_screen_load(target)`。
- page5 的 4 个设置项行 (`设置项：*` 节点) 同理: WiFi设置→p6, 屏幕亮度→p8, 网络信息→p10, 关于设备→inert。
- page6 的网络行 (`选择网络：*`) → p7 (WiFi 密码页)。
- 各页 `返回` 节点绑定点击 → parent。
- 屏幕对象创建后缓存复用 (不每次重建)。

## 4. 资源 (图片) 方案

35 个图片引用全部已存在于 `assets/`, 编译为 LVGL C 数组 (RGB565+Alpha), 输出到 `ui/assets/`。

- 背景类 (7): `img_background`, `img_static_page_{1,2,4,5,9,10}`
- 图标类 (28): `img_icon_back / refresh / location / drop / calendar / clock_blue / eye_off / lock / signal / sun_high / sun_low / claude_logo / menu_{clock,forecast,claude,settings,host} / settings_{wifi,sun,info,network} / wifi_{big,small,top,connected} / wx_{cloudy,partly,rain}` 等
- 天气图标复用集 (页2/页3 共用, 132×92 源文件): `img_wx_{sunny,partly,cloudy,rain,thunder,snow}`, 运行时按 `weather_icon_t` 调 `lv_image_set_src`。

转换工具: `tools/gen_assets.py` 调用 LVGL v9 自带 `scripts/LVGLImage.py`, 统一生成 `LV_IMAGE_DECLARE`。`gen_icons.py` / `gen_weather_icons.py` (已存在) 负责 PNG 源的再生成 (见记忆 `pen-icon-regeneration`)。

## 5. 字体方案

- design.pen: `fontFamily=Inter`, 内容含中文, 字号 `{11,12,13,14,15,16,17,18,20,26,36,52}` (12 种), 字重 `{500,600,700,800}`。
- Inter 无中文字形 → 混合字体: **Inter (ASCII/数字)** + **Noto Sans SC (中文子集)**。
- 中文覆盖: design.pen 出现字形 + 常用 UI/天气/城市字符子集 (数百字形/尺寸)。
- 为 12 个字号各生成一个 LVGL 字体: `font_inter_{11..52}` (字重就近映射, Bold 文本用粗体源)。
- 生成脚本 `tools/gen_fonts.sh` (lv_font_conv, 已安装)。中文源若 `.ttc` 不被 lv_font_conv 接受, 用 fonttools 提取单 face 或下载 Noto Sans SC OTF。

## 6. 数据接口 (`ui/ui_data.h`)

每个领域一组结构体 + `ui_*_update()` setter。各页 `create()` 后立即用 demo 数据填充以便即时查看。

```c
typedef enum { WX_SUNNY, WX_PARTLY, WX_CLOUDY, WX_RAIN, WX_THUNDER, WX_SNOW } weather_icon_t;

/* page2 天气时钟 */
typedef struct {
    char city[32]; char date[24]; char weekday[12]; char time_str[12];
    char weather[16]; weather_icon_t icon;
    int temperature; int feels_like; int humidity; int wifi_level; /* 0-4 */
} weather_clock_data_t;
void ui_clock_update(weather_clock_data_t *d);

/* page3 天气预报 (3 天) */
typedef struct { char date[12]; char dayname[12]; char weather[16];
    weather_icon_t icon; char temp_range[16]; char humidity[8]; } forecast_day_t;
typedef struct { forecast_day_t day[3]; } forecast_data_t;
void ui_forecast_update(forecast_data_t *d);

/* page4 Claude 消耗 */
typedef struct {
    char update_time[16];
    char daily_label[32]; char daily_cost[24]; int daily_pct;
    char model_name[32]; char model_cost[24]; int model_pct;
    char remain_hours[16]; int remain_hours_pct;
    char remain_week[16]; char remain_week_date[24]; int remain_week_pct;
} claude_usage_t;
void ui_claude_update(claude_usage_t *d);

/* page6 WiFi 设置 */
typedef struct { char ssid[33]; int locked; int signal; } wifi_ap_t; /* signal 0-4 */
typedef struct { char ssid[33]; char ip[16]; int locked; int signal;
    wifi_ap_t list[5]; int list_count; } wifi_settings_t;
void ui_wifi_update(wifi_settings_t *d);

/* page7 WiFi 密码 */
typedef struct { char ssid[33]; char enc_type[24]; char password[64];
    int show_password; int save_password; } wifi_connect_t;
void ui_wifi_connect_update(wifi_connect_t *d);

/* page8 屏幕亮度 */
typedef struct { int level; int auto_brightness; } brightness_t; /* level 0-100 */
void ui_brightness_update(brightness_t *d);

/* page9 主机监控 */
typedef struct { int cpu_pct; char cpu_sub[24]; int mem_pct; char mem_sub[24];
    int disk_pct; char disk_sub[24]; char up_speed[16]; char down_speed[16];
    char uptime[32]; } host_monitor_t;
void ui_host_update(host_monitor_t *d);

/* page10 网络信息 */
typedef struct { char wifi_name[33]; char ip[16]; char gateway[16];
    char netmask[16]; char dns[16]; } netinfo_t;
void ui_netinfo_update(netinfo_t *d);
```

> 页 1 (菜单) 与页 5 (设置) 文本基本静态, 不需 update 接口 (或仅预留空 setter)。

## 7. 工程结构

```text
esp32-weather/
├── CMakeLists.txt          # FetchContent 拉取 LVGL v9.x; 链接 SDL2; 构建 weather_sim
├── lv_conf.h               # LV_COLOR_DEPTH=16; 启用 SDL 驱动 + 12 字体 + lv_image
├── sim/
│   └── main.c              # SDL2 入口: lv_sdl_window + 鼠标输入 + lv_tick / lv_timer 主循环
├── ui/
│   ├── ui.h / ui.c         # 应用初始化 + 屏幕注册表 + 导航 (parent 表)
│   ├── ui_theme.h          # 颜色常量 (#010814/#051628/#1D3D5D/#FFFFFF…) + 共享样式
│   ├── ui_fonts.h          # 12 个字体 extern 声明
│   ├── ui_data.h           # 第 6 节的结构体 + ui_*_update 声明
│   ├── pages/
│   │   ├── ui_page1_menu.c/.h ... ui_page10_netinfo.c/.h
│   │   └── (每页: ui_pageN_create(void) → lv_obj_t*; ui_pageN_update(data))
│   └── assets/
│       ├── ui_assets.h     # 统一 LV_IMAGE_DECLARE
│       ├── img_*.c         # 生成的图像 C 数组
│       └── font_inter_*.c  # 生成的字体 C 数组
└── tools/
    ├── gen_assets.py       # PNG → LVGL C (LVGLImage.py)
    └── gen_fonts.sh        # TTF → LVGL 字体 C
```

模块边界: 每页一个 `.c/.h`, 仅暴露 `create` + `update`; 页面之间不互相引用 (导航经 `ui.c` 注册表)。资源与字体与页面代码解耦。

## 8. 编译运行 (PC)

```bash
python3 tools/gen_assets.py      # PNG → C 数组 (一次性)
bash    tools/gen_fonts.sh       # 字体 → C 数组 (一次性)

cmake -B build
cmake --build build -j
./build/weather_sim              # 480×320 窗口, 鼠标点击导航
```

依赖: SDL2 2.32.x (已装), LVGL v9.x (CMake 自动拉取), lv_font_conv (已装), Python3+PIL (已装)。

## 9. ESP32-S3 迁移路径 (后续, 非本期实现)

`ui/` 与 `ui/assets/` 原样复用; 仅替换 `sim/main.c` 为 esp_lcd/LovyanGFX 显示 flush + 触摸输入驱动; `lv_conf.h` 已为 16-bit, 字体/图片已是 C 数组无文件系统依赖。

## 10. 验收标准

1. 优先解析并严格还原 `design.pen` (坐标/字号/颜色 ≤2px)。
2. 全部 icon/logo/复杂图形使用 PNG 资源, 无代码重画 (页4/8/9 数据控件除外: 为活数据可视化, 经确认使用 lv_arc/lv_bar/lv_slider)。
3. 全部动态项走结构体接口, 无硬编码。
4. `./build/weather_sim` 本机可运行, 10 页可点击导航 (按第 3 节层级)。
5. 目录结构如第 7 节, 模块清晰。
6. 16-bit RGB565, 颜色与 ESP32 屏一致。
7. 仅 LVGL+SDL2 依赖, 后续可迁移 ESP32-S3。

## 11. 已知例外 / 决策记录

- **lv_arc/lv_bar/lv_slider 例外**: 用户规则禁用 lv_arc/lv_line/lv_canvas, 但页4 (进度条)、页8 (亮度滑块)、页9 (CPU/内存/磁盘环) 为 *活数据可视化*, 经用户确认使用原生控件 (非装饰图标)。
- **字体替换**: "Inter" 中文部分用 Noto Sans SC 替代 (Inter 无中文字形), 数字/ASCII 保留 Inter。
- **关于设备**: 设置页该项无对应设计页面, 点击暂不响应。
- **页 7 "保存密码" 勾选**: 用 `lv_checkbox` (替代 design.pen 中的两条 line + 勾选框矩形)。
- **页 8 亮度滑块**: 用 `lv_slider`。
```
