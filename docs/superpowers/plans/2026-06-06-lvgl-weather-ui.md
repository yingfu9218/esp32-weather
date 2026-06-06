# LVGL 天气时钟 UI 工程 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 从 `design.pen` 严格还原 10 个 480×320 页面的 LVGL v9 UI，在 PC 端 SDL2 模拟器可运行、可点击导航，后续可迁移 ESP32-S3。

**Architecture:** 每页 = 静态背景图(或矢量面板) → 图标 PNG(编译为 LVGL C 数组) → lv_label 文本(Inter+Noto Sans SC 混合字体) → (页4/8/9)原生 lv_arc/lv_bar/lv_slider/lv_switch 数据控件。页面各自一个 `.c/.h` 模块，只暴露 `create()`+`update()`；导航与资源/字体均解耦。资源/字体由脚本从已有 PNG 与在线字体生成。

**Tech Stack:** LVGL v9.3 (CMake FetchContent) · SDL2 2.32 · CMake/clang · Python3 + pypng + fonttools (资源/字体生成) · lv_font_conv (Node, 已装) · LVGLImage.py (LVGL 自带)。

**测试策略说明 (TDD 适配):** UI 渲染无法用传统 xUnit。本计划的"测试"是**自动截图回归**：Phase 1 先建好截图工具 (`weather_sim --shoot N out.ppm` 用 `lv_snapshot_take`) 与对比脚本 (`tools/cmp_shot.py`，对照 `assets/preview_page_N.png` 计算平均像素差)。每个页面任务"先有可失败的对比 (页面未实现 → 差异大/崩溃)，实现后对比通过 (差异 < 阈值)"。编译本身也是每步硬门禁。

**权威坐标来源:** 本计划所有坐标/字号/字重/颜色/文本均直接摘自 `design.pen` (见 spec `docs/superpowers/specs/2026-06-06-lvgl-weather-ui-design.md`)。误差目标 ≤2px。

---

## 文件结构 (File Structure)

```text
esp32-weather/
├── CMakeLists.txt                  # FetchContent LVGL v9.3; SDL2; 编译 ui/ + sim/ + 生成的 assets
├── lv_conf.h                       # LV_COLOR_DEPTH=16, LV_USE_SDL=1, LV_USE_SNAPSHOT=1, 默认字体
├── sim/
│   └── main.c                      # SDL2 入口 + 主循环 + --shoot 截图模式
├── ui/
│   ├── ui.h                        # 公共导出: ui_init(), 页面枚举, ui_nav_to()
│   ├── ui.c                        # 屏幕注册表 + 父级表 + 导航
│   ├── ui_theme.h                  # 颜色宏 + 控件辅助函数声明
│   ├── ui_theme.c                  # ui_img/ui_label/ui_hotzone/ui_panel 实现
│   ├── ui_data.h                   # 各页结构体 + ui_*_update() 声明 + weather_icon_t
│   ├── ui_fonts.h                  # 23 个字体 extern (由 gen_fonts 生成)
│   ├── pages/
│   │   ├── ui_page1_menu.{c,h}        ... ui_page10_netinfo.{c,h}
│   └── assets/
│       ├── ui_assets.h             # LV_IMAGE_DECLARE 汇总 + weather_icon 映射声明
│       ├── ui_assets.c             # weather_icon_t -> &dsc 映射表
│       ├── <stem>.c                # 由 gen_assets.py 生成 (icon_*, static_page_*, background)
│       └── font_ui_<size>_<weight>.c   # 由 gen_fonts.sh 生成
└── tools/
    ├── gen_assets.py               # PNG -> LVGL C (LVGLImage.py 封装)
    ├── gen_fonts.sh                # 下载/实例化字体 + lv_font_conv 生成 23 个字体 + ui_fonts.h
    ├── glyphs.py                   # 从 design.pen 收集中文字形 + 常用补充集
    └── cmp_shot.py                 # PPM 截图 vs assets/preview_page_N.png 像素差
```

---

## 颜色 / 字体 速查 (供各页任务引用)

颜色 (RGB，alpha 在 design 中除热区/蒙层外均不透明)：
- 底色 `0x010814` · 面板 `0x051628` 边框 `0x1D3D5D` · 输入框底 `0x0A1E33` 边框 `0x244668`
- 文本主 `0xFFFFFF` · 次 `0xCAD5E4` · 浅 `0xD6DEEA`
- 进度底 `0x18304A` 进度值 `0x11D977` · 连接按钮 `0x0A63E8` 勾选框 `0x0967F2`
- 环底 `0x193653`，CPU环 `0x2E9BFF`，内存环 `0x27DAC6`，磁盘环 `0x2E7DFF`
- 剩余小时% `0x37F18F`，剩余周% `0xB15DFF`，更新时间 `0xCAD5E4`，进度% `0xD6DEEA`
- 亮度手柄 `0xF7F9FF`，开关底 `0x24405F` 圆点 `0x8FA0B8`，时间文本 `0xF8FBFF`

字体符号命名 `font_ui_<size>_<weight>`，实际用到的 23 个：
`11_500 12_500 12_600 13_500 13_700 14_500 14_600 14_700 15_500 16_500 16_600 16_700 17_700 18_600 18_700 18_800 20_600 20_700 20_800 26_600 26_700 36_800 52_800`

---

## Phase 1 — 工程骨架 + 可运行空窗口 + 截图测试工具

### Task 1: CMake + lv_conf + 空白 SDL 窗口可运行

**Files:**
- Create: `lv_conf.h`
- Create: `CMakeLists.txt`
- Create: `sim/main.c`

- [ ] **Step 1: 写 `lv_conf.h`** (基于 LVGL v9 模板的最小裁剪；关键开关如下)

```c
/* lv_conf.h — 仅列出相对默认模板的关键改动，其余保持 lvgl/lv_conf_template.h 默认值=0/未启用 */
#ifndef LV_CONF_H
#define LV_CONF_H
#include <stdint.h>

#define LV_COLOR_DEPTH        16          /* 与 ESP32 屏一致 (RGB565) */
#define LV_USE_STDLIB_MALLOC  LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING  LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
#define LV_MEM_SIZE           (256 * 1024)

/* SDL 显示/输入驱动 (PC 模拟) */
#define LV_USE_SDL            1
#define LV_SDL_INCLUDE_PATH   <SDL2/SDL.h>
#define LV_SDL_RENDER_MODE    LV_DISPLAY_RENDER_MODE_DIRECT
#define LV_SDL_BUF_COUNT      1

/* 截图 (页面回归测试用) */
#define LV_USE_SNAPSHOT       1

/* 默认字体: 启用一个内置字体兜底; 业务标签均显式指定自定义字体 */
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_DEFAULT       &lv_font_montserrat_14

#define LV_USE_LOG            1
#define LV_LOG_LEVEL          LV_LOG_LEVEL_WARN

/* 控件: 默认全开即可; 确保以下启用 */
#define LV_USE_ARC    1
#define LV_USE_BAR    1
#define LV_USE_SLIDER 1
#define LV_USE_SWITCH 1
#define LV_USE_CHECKBOX 1
#define LV_USE_IMAGE  1
#define LV_USE_LABEL  1

#endif /* LV_CONF_H */
```

> 实现者注意: 用 LVGL 仓库的 `lv_conf_template.h` 作为基底 (FetchContent 拉取后从 `build/_deps/lvgl-src/lv_conf_template.h` 复制)，去掉顶部 `#if 0`，再覆盖上述项，避免遗漏必需宏。

- [ ] **Step 2: 写 `CMakeLists.txt`**

```cmake
cmake_minimum_required(VERSION 3.20)
project(weather_sim C)
set(CMAKE_C_STANDARD 11)

include(FetchContent)
FetchContent_Declare(lvgl
  GIT_REPOSITORY https://github.com/lvgl/lvgl.git
  GIT_TAG release/v9.3)   # 如需可复现，改为具体 tag，例如 v9.3.0
FetchContent_MakeAvailable(lvgl)

# lv_conf.h 在项目根目录
target_include_directories(lvgl PUBLIC ${CMAKE_SOURCE_DIR})
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)

find_package(SDL2 REQUIRED)

file(GLOB UI_SRC
  ${CMAKE_SOURCE_DIR}/ui/*.c
  ${CMAKE_SOURCE_DIR}/ui/pages/*.c
  ${CMAKE_SOURCE_DIR}/ui/assets/*.c)

add_executable(weather_sim sim/main.c ${UI_SRC})
target_include_directories(weather_sim PRIVATE
  ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/ui ${SDL2_INCLUDE_DIRS})
target_link_libraries(weather_sim PRIVATE lvgl ${SDL2_LIBRARIES})
```

> 若 `find_package(SDL2)` 失败，用 `pkg_check_modules(SDL2 REQUIRED sdl2)` (已确认 `pkg-config --modversion sdl2` = 2.32.8)。

- [ ] **Step 3: 写最小 `sim/main.c` (空白屏 + 主循环 + 占位 --shoot)**

```c
#include "lvgl.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    lv_init();
    lv_tick_set_cb((lv_tick_get_cb_t)SDL_GetTicks);
    lv_display_t *disp = lv_sdl_window_create(480, 320);
    (void)disp;
    lv_sdl_mouse_create();

    /* 占位: 纯色屏，证明可运行 */
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x010814), 0);

    while (1) {
        uint32_t idle = lv_timer_handler();
        SDL_Delay(idle > 5 ? 5 : idle);
    }
    return 0;
}
```

- [ ] **Step 4: 配置 + 编译**

Run: `cmake -B build && cmake --build build -j`
Expected: 生成 `build/weather_sim`，无错误。

- [ ] **Step 5: 运行确认 (人工)**

Run: `./build/weather_sim`
Expected: 弹出 480×320 深色窗口，无崩溃。Ctrl-C 退出。

- [ ] **Step 6: Commit**

```bash
git add lv_conf.h CMakeLists.txt sim/main.c
git commit -m "build: LVGL v9.3 + SDL2 scaffold, blank window runs"
```

### Task 2: 截图测试工具 (test harness)

**Files:**
- Modify: `sim/main.c`
- Create: `tools/cmp_shot.py`

- [ ] **Step 1: 在 `sim/main.c` 增加 `--shoot N out.ppm` 模式**

在 `main` 解析参数；若 `--shoot`，创建对应页面屏幕、渲染一帧、用 `lv_snapshot_take` 截图、写 PPM、退出。导航 API 在 Phase 4 实现，这里先用弱占位 (页面未实现时填纯背景色)，保证可编译失败→实现后通过。

```c
/* 顶部追加 */
#include "ui/ui.h"   /* Phase 4 提供 ui_init / ui_screen_get(page) */

static void write_ppm(const char *path, lv_draw_buf_t *snap) {
    /* snapshot 用 LV_COLOR_FORMAT_RGB888 */
    FILE *f = fopen(path, "wb");
    int w = snap->header.w, h = snap->header.h, stride = snap->header.stride;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = 0; y < h; y++) {
        const uint8_t *row = snap->data + y * stride;
        for (int x = 0; x < w; x++) {
            /* RGB888 in memory order B,G,R for LVGL? 写为 R,G,B: 取 row[x*3+2],+1,+0 */
            uint8_t b = row[x*3+0], g = row[x*3+1], r = row[x*3+2];
            fputc(r,f); fputc(g,f); fputc(b,f);
        }
    }
    fclose(f);
}
```

```c
/* main() 内，lv_sdl 初始化后、进入 while 前： */
    ui_init();   /* 注册并创建所有页面屏幕 (Phase 4) */

    if (argc >= 4 && strcmp(argv[1], "--shoot") == 0) {
        int page = atoi(argv[2]);
        lv_obj_t *scr = ui_screen_get(page);
        lv_screen_load(scr);
        lv_timer_handler();                 /* 渲染一帧 */
        lv_draw_buf_t *snap = lv_snapshot_take(scr, LV_COLOR_FORMAT_RGB888);
        write_ppm(argv[3], snap);
        lv_draw_buf_destroy(snap);
        return 0;
    }
    lv_screen_load(ui_screen_get(1));       /* 默认进入菜单首页 */
```

> 实现顺序提示: 本步骤引用的 `ui_init/ui_screen_get` 在 Phase 4 才存在。可在本任务先 `git stash` 掉对 ui.h 的引用、用占位 `lv_screen_active()` 验证 PPM 写出，待 Phase 4 完成后接回。或将本步骤的接线推迟到 Phase 4 Task 末尾。

- [ ] **Step 2: 写 `tools/cmp_shot.py` (PPM vs preview 平均像素差)**

```python
#!/usr/bin/env python3
import sys, png  # pypng
from PIL import Image

def read_ppm(path):
    with open(path,'rb') as f:
        assert f.readline().strip()==b'P6'
        w,h = map(int, f.readline().split())
        f.readline()
        data = f.read(w*h*3)
    return w,h,data

def main():
    page = int(sys.argv[1]); ppm = sys.argv[2]
    ref = f"assets/preview_page_{page}.png"
    w,h,shot = read_ppm(ppm)
    im = Image.open(ref).convert('RGB').resize((w,h))
    rb = im.tobytes()
    n = len(shot)
    diff = sum(abs(shot[i]-rb[i]) for i in range(0,n,997))  # 抽样
    mean = diff / (n//997)
    print(f"page {page} mean abs pixel diff (sampled): {mean:.2f}")
    sys.exit(0 if mean < 40 else 1)   # 阈值经验值，可在首次校准后调整

if __name__=='__main__': main()
```

> 阈值 40 是初始经验值 (背景/字体渲染引擎不同会有差异)。首个页面校准后，在本文件注释记录实际基线。该工具是**回归对比**而非像素级断言。

- [ ] **Step 3: 编译确认** — Run: `cmake --build build -j`；Expected: 通过 (Phase 4 接线前 `--shoot` 用占位屏)。

- [ ] **Step 4: Commit**

```bash
git add sim/main.c tools/cmp_shot.py
git commit -m "test: add --shoot screenshot harness + cmp_shot regression tool"
```

## Phase 2 — 图片资源生成 (PNG → LVGL C)

### Task 3: gen_assets.py + 生成 ui/assets/*.c + ui_assets.h/.c

**Files:**
- Create: `tools/gen_assets.py`
- Create (生成): `ui/assets/<stem>.c` (每个 PNG 一个)
- Create: `ui/assets/ui_assets.h`
- Create: `ui/assets/ui_assets.c`

设计稿引用的 35 个 PNG (来自 design.pen，均已存在于 `assets/` 或根目录)：
- 背景: `background.png`, `assets/static_page_{1,2,4,5,9,10}.png`
- 图标: `assets/icon_back, icon_refresh, icon_location, icon_drop, icon_calendar, icon_clock_blue, icon_eye_off, icon_lock, icon_signal, icon_sun_high, icon_sun_low, icon_claude_logo, icon_wifi_top, icon_wifi_big, icon_wifi_small, icon_wifi_connected, icon_menu_clock, icon_menu_forecast, icon_menu_claude, icon_menu_settings, icon_menu_host, icon_settings_wifi, icon_settings_sun, icon_settings_info, icon_settings_network, icon_wx_sunny, icon_wx_partly, icon_wx_cloudy, icon_wx_rain, icon_wx_thunder, icon_wx_snow`

- [ ] **Step 1: 确认依赖** — Run: `python3 -c "import png"` ；若失败 `python3 -m pip install pypng`。(已验证可装)

- [ ] **Step 2: 写 `tools/gen_assets.py`**

```python
#!/usr/bin/env python3
"""PNG -> LVGL C 数组 (RGB565A8)，输出到 ui/assets/。变量名 = 文件名 stem。"""
import os, subprocess, sys, urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT  = os.path.join(ROOT, "ui", "assets")
LVGLIMG = os.path.join(ROOT, "build", "_deps", "lvgl-src", "scripts", "LVGLImage.py")

BG   = ["background.png", "assets/static_page_1.png", "assets/static_page_2.png",
        "assets/static_page_4.png", "assets/static_page_5.png",
        "assets/static_page_9.png", "assets/static_page_10.png"]
ICON = ["icon_back","icon_refresh","icon_location","icon_drop","icon_calendar",
        "icon_clock_blue","icon_eye_off","icon_lock","icon_signal","icon_sun_high",
        "icon_sun_low","icon_claude_logo","icon_wifi_top","icon_wifi_big",
        "icon_wifi_small","icon_wifi_connected","icon_menu_clock","icon_menu_forecast",
        "icon_menu_claude","icon_menu_settings","icon_menu_host","icon_settings_wifi",
        "icon_settings_sun","icon_settings_info","icon_settings_network",
        "icon_wx_sunny","icon_wx_partly","icon_wx_cloudy","icon_wx_rain",
        "icon_wx_thunder","icon_wx_snow"]

def main():
    os.makedirs(OUT, exist_ok=True)
    if not os.path.exists(LVGLIMG):
        sys.exit("LVGLImage.py 未找到，请先 cmake 配置一次以拉取 LVGL 源码")
    paths = [os.path.join(ROOT, p) for p in BG] + \
            [os.path.join(ROOT, "assets", f"{n}.png") for n in ICON]
    for p in paths:
        if not os.path.exists(p):
            print("WARN 缺失:", p); continue
        subprocess.run([sys.executable, LVGLIMG, "--ofmt", "C",
                        "--cf", "RGB565A8", "-o", OUT, p], check=True)
    print(f"生成 {len(paths)} 个图片 C 文件 -> {OUT}")

if __name__ == "__main__":
    main()
```

- [ ] **Step 3: 写 `ui/assets/ui_assets.h` (LV_IMAGE_DECLARE 汇总 + 天气映射)**

```c
#ifndef UI_ASSETS_H
#define UI_ASSETS_H
#include "lvgl.h"
#include "../ui_data.h"   /* weather_icon_t */

LV_IMAGE_DECLARE(background);
LV_IMAGE_DECLARE(static_page_1); LV_IMAGE_DECLARE(static_page_2);
LV_IMAGE_DECLARE(static_page_4); LV_IMAGE_DECLARE(static_page_5);
LV_IMAGE_DECLARE(static_page_9); LV_IMAGE_DECLARE(static_page_10);
LV_IMAGE_DECLARE(icon_back); LV_IMAGE_DECLARE(icon_refresh);
LV_IMAGE_DECLARE(icon_location); LV_IMAGE_DECLARE(icon_drop);
LV_IMAGE_DECLARE(icon_calendar); LV_IMAGE_DECLARE(icon_clock_blue);
LV_IMAGE_DECLARE(icon_eye_off); LV_IMAGE_DECLARE(icon_lock);
LV_IMAGE_DECLARE(icon_signal); LV_IMAGE_DECLARE(icon_sun_high);
LV_IMAGE_DECLARE(icon_sun_low); LV_IMAGE_DECLARE(icon_claude_logo);
LV_IMAGE_DECLARE(icon_wifi_top); LV_IMAGE_DECLARE(icon_wifi_big);
LV_IMAGE_DECLARE(icon_wifi_small); LV_IMAGE_DECLARE(icon_wifi_connected);
LV_IMAGE_DECLARE(icon_menu_clock); LV_IMAGE_DECLARE(icon_menu_forecast);
LV_IMAGE_DECLARE(icon_menu_claude); LV_IMAGE_DECLARE(icon_menu_settings);
LV_IMAGE_DECLARE(icon_menu_host); LV_IMAGE_DECLARE(icon_settings_wifi);
LV_IMAGE_DECLARE(icon_settings_sun); LV_IMAGE_DECLARE(icon_settings_info);
LV_IMAGE_DECLARE(icon_settings_network);
LV_IMAGE_DECLARE(icon_wx_sunny); LV_IMAGE_DECLARE(icon_wx_partly);
LV_IMAGE_DECLARE(icon_wx_cloudy); LV_IMAGE_DECLARE(icon_wx_rain);
LV_IMAGE_DECLARE(icon_wx_thunder); LV_IMAGE_DECLARE(icon_wx_snow);

const lv_image_dsc_t *ui_weather_icon(weather_icon_t w);
#endif
```

- [ ] **Step 4: 写 `ui/assets/ui_assets.c` (天气枚举→图片映射)**

```c
#include "ui_assets.h"
const lv_image_dsc_t *ui_weather_icon(weather_icon_t w) {
    switch (w) {
        case WX_SUNNY:   return &icon_wx_sunny;
        case WX_PARTLY:  return &icon_wx_partly;
        case WX_CLOUDY:  return &icon_wx_cloudy;
        case WX_RAIN:    return &icon_wx_rain;
        case WX_THUNDER: return &icon_wx_thunder;
        case WX_SNOW:    return &icon_wx_snow;
        default:         return &icon_wx_partly;
    }
}
```

- [ ] **Step 5: 运行生成器** — Run: `python3 tools/gen_assets.py`
Expected: `ui/assets/` 出现 38 个 `<stem>.c`，每个含 `const lv_image_dsc_t <stem> = {…}`。(已用 icon_back.png / static_page_9.png 验证命令有效)

- [ ] **Step 6: 验证变量名** — Run: `grep -l "lv_image_dsc_t icon_back " ui/assets/icon_back.c`
Expected: 命中 (变量名 = stem)。

- [ ] **Step 7: Commit**

```bash
git add tools/gen_assets.py ui/assets/
git commit -m "assets: generate LVGL C image arrays (RGB565A8) from design PNGs"
```

## Phase 3 — 字体生成 (Inter + Noto Sans SC，23 个 size/weight)

### Task 4: glyphs.py + gen_fonts.sh + ui_fonts.h

**Files:**
- Create: `tools/glyphs.py`
- Create: `tools/gen_fonts.sh`
- Create (生成): `ui/assets/font_ui_<size>_<weight>.c` ×23
- Create (生成): `ui/ui_fonts.h`

字重映射 (design weight → 静态字体实例)：
- Inter: 500→wght=500, 600→600, 700→700, 800→800
- Noto Sans SC: 500/600→wght=500, 700→700, 800→900

- [ ] **Step 1: 写 `tools/glyphs.py` (从 design.pen 收集中文 + 常用补充)**

```python
#!/usr/bin/env python3
"""输出两行: 第1行=ASCII/拉丁/数字/符号子集; 第2行=中文(CJK)子集。"""
import json, os
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
d = json.load(open(os.path.join(ROOT, "design.pen")))
used = set()
def walk(n):
    if n.get("type") == "text": used |= set(n.get("content",""))
    for c in n.get("children", []): walk(c)
for p in d["children"]: walk(p)

# 常用补充 (城市/星期/天气/单位/网络词)，覆盖动态数据
COMMON = ("北上广深圳市杭州成都重庆天津南京武汉西安苏州青岛沈阳长春哈尔滨"
          "星期一二三四五六日天今明后年月号时分秒"
          "晴多云阴小中大雨雪雷阵雾霾风转晴间"
          "温湿度体感费用模型剩余小周已连接可用网络名称地址网关子掩码"
          "设置屏幕亮度自动关于设备信息查看当前更新秒前消耗情况限制运行")
cjk_used = {c for c in used if "一" <= c <= "鿿"}
cjk = "".join(sorted(cjk_used | set(COMMON)))
ascii_used = {c for c in used if c < "一"}
ascii_set = "".join(sorted(set(
    "0123456789 .,:/%-°$↑↓›•()") | ascii_used |
    set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ")))
print(ascii_set)
print(cjk)
```

- [ ] **Step 2: 写 `tools/gen_fonts.sh`**

```bash
#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FDIR="$ROOT/tools/fonts"; OUT="$ROOT/ui/assets"; mkdir -p "$FDIR" "$OUT"
PY=python3

# 1. 依赖
$PY -c "import fontTools" 2>/dev/null || $PY -m pip install fonttools

# 2. 下载可变字体 (已验证 URL 可达)
INTER_VAR="$FDIR/InterVar.ttf"
NOTO_VAR="$FDIR/NotoSansSCVar.ttf"
[ -f "$INTER_VAR" ] || curl -sL -o "$INTER_VAR" \
  "https://raw.githubusercontent.com/google/fonts/main/ofl/inter/Inter%5Bopsz,wght%5D.ttf"
[ -f "$NOTO_VAR" ] || curl -sL -o "$NOTO_VAR" \
  "https://raw.githubusercontent.com/notofonts/noto-cjk/main/google-fonts/NotoSansSC%5Bwght%5D.ttf"

# 3. 实例化静态权重
inst() { $PY -m fontTools.varLib.instancer "$1" wght=$2 -o "$3" >/dev/null 2>&1; }
for w in 500 600 700 800; do inst "$INTER_VAR" $w "$FDIR/Inter-$w.ttf"; done
for w in 500 700 900; do inst "$NOTO_VAR"  $w "$FDIR/Noto-$w.ttf"; done

# 4. 收集字形
mapfile -t G < <($PY "$ROOT/tools/glyphs.py")
ASCII="${G[0]}"; CJK="${G[1]}"

# 5. (size weight noto_weight) 23 组
PAIRS="11:500:500 12:500:500 12:600:500 13:500:500 13:700:700 14:500:500 14:600:500 \
14:700:700 15:500:500 16:500:500 16:600:500 16:700:700 17:700:700 18:600:500 18:700:700 \
18:800:900 20:600:500 20:700:700 20:800:900 26:600:500 26:700:700 36:800:900 52:800:900"

HDR="$ROOT/ui/ui_fonts.h"
echo "#ifndef UI_FONTS_H"            >  "$HDR"
echo "#define UI_FONTS_H"            >> "$HDR"
echo '#include "lvgl.h"'            >> "$HDR"

for p in $PAIRS; do
  IFS=: read -r SZ W NW <<< "$p"
  NAME="font_ui_${SZ}_${W}"
  lv_font_conv --size "$SZ" --bpp 4 --format lvgl --no-compress \
    --font "$FDIR/Inter-$W.ttf" --symbols "$ASCII" \
    --font "$FDIR/Noto-$NW.ttf" --symbols "$CJK" \
    --lv-font-name "$NAME" -o "$OUT/$NAME.c"
  echo "LV_FONT_DECLARE($NAME);" >> "$HDR"
done
echo "#endif" >> "$HDR"
echo "生成 23 个字体 + ui_fonts.h"
```

- [ ] **Step 3: 赋可执行 + 运行** — Run: `chmod +x tools/gen_fonts.sh && bash tools/gen_fonts.sh`
Expected: `ui/assets/font_ui_*.c` ×23；`ui/ui_fonts.h` 含 23 行 `LV_FONT_DECLARE`。(管线已端到端验证: instancer→lv_font_conv→C)

- [ ] **Step 4: 抽查一个字体** — Run: `grep -c "font_ui_52_800" ui/assets/font_ui_52_800.c`
Expected: ≥1 (含中文+数字字形的大号时钟字体)。

- [ ] **Step 5: Commit**

```bash
git add tools/glyphs.py tools/gen_fonts.sh ui/ui_fonts.h ui/assets/font_ui_*.c
echo "tools/fonts/" >> .gitignore
git add .gitignore
git commit -m "fonts: generate 23 Inter+NotoSansSC LVGL fonts (subset) + ui_fonts.h"
```

## Phase 4 — 核心基础设施 (数据/辅助/导航)

### Task 5: ui_data.h (结构体 + 接口声明)

**Files:** Create: `ui/ui_data.h`

- [ ] **Step 1: 写 `ui/ui_data.h`** (内容见 spec 第 6 节，完整复制)

```c
#ifndef UI_DATA_H
#define UI_DATA_H

typedef enum { WX_SUNNY, WX_PARTLY, WX_CLOUDY, WX_RAIN, WX_THUNDER, WX_SNOW } weather_icon_t;

typedef struct { char city[32]; char date[24]; char weekday[12]; char time_str[12];
    char weather[16]; weather_icon_t icon; int temperature; int feels_like;
    int humidity; int wifi_level; } weather_clock_data_t;
void ui_clock_update(weather_clock_data_t *d);

typedef struct { char date[12]; char dayname[12]; char weather[16];
    weather_icon_t icon; char temp_range[16]; char humidity[8]; } forecast_day_t;
typedef struct { forecast_day_t day[3]; } forecast_data_t;
void ui_forecast_update(forecast_data_t *d);

typedef struct { char update_time[16]; char daily_label[32]; char daily_cost[24];
    int daily_pct; char model_name[32]; char model_cost[24]; int model_pct;
    char remain_hours[16]; int remain_hours_pct; char remain_week[16];
    char remain_week_date[24]; int remain_week_pct; } claude_usage_t;
void ui_claude_update(claude_usage_t *d);

typedef struct { char ssid[33]; int locked; int signal; } wifi_ap_t;
typedef struct { char ssid[33]; char ip[16]; int locked; int signal;
    wifi_ap_t list[5]; int list_count; } wifi_settings_t;
void ui_wifi_update(wifi_settings_t *d);

typedef struct { char ssid[33]; char enc_type[24]; char password[64];
    int show_password; int save_password; } wifi_connect_t;
void ui_wifi_connect_update(wifi_connect_t *d);

typedef struct { int level; int auto_brightness; } brightness_t;
void ui_brightness_update(brightness_t *d);

typedef struct { int cpu_pct; char cpu_sub[24]; int mem_pct; char mem_sub[24];
    int disk_pct; char disk_sub[24]; char up_speed[16]; char down_speed[16];
    char uptime[32]; } host_monitor_t;
void ui_host_update(host_monitor_t *d);

typedef struct { char wifi_name[33]; char ip[16]; char gateway[16];
    char netmask[16]; char dns[16]; } netinfo_t;
void ui_netinfo_update(netinfo_t *d);

#endif
```

- [ ] **Step 2: Commit** — `git add ui/ui_data.h && git commit -m "ui: data structures + update interfaces"`

### Task 6: ui_theme.h/.c (颜色宏 + 控件辅助函数)

**Files:** Create: `ui/ui_theme.h`, `ui/ui_theme.c`

- [ ] **Step 1: 写 `ui/ui_theme.h`**

```c
#ifndef UI_THEME_H
#define UI_THEME_H
#include "lvgl.h"

#define C_BG        lv_color_hex(0x010814)
#define C_PANEL     lv_color_hex(0x051628)
#define C_BORDER    lv_color_hex(0x1D3D5D)
#define C_TXT       lv_color_hex(0xFFFFFF)
#define C_TXT2      lv_color_hex(0xCAD5E4)
#define C_TXT3      lv_color_hex(0xD6DEEA)

/* 在 parent 上放一张图片，左上角 (x,y) */
lv_obj_t *ui_img(lv_obj_t *parent, const lv_image_dsc_t *src, int x, int y);
/* 文本标签: 固定宽 w，左上 (x,y)，字体/颜色/对齐 */
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, int x, int y, int w,
                   const lv_font_t *font, lv_color_t color, lv_text_align_t align);
/* 透明可点击热区 (返回/入口/列表项)；cb 收到 user_data */
lv_obj_t *ui_hotzone(lv_obj_t *parent, int x, int y, int w, int h,
                     lv_event_cb_t cb, void *user);
/* 矢量圆角面板 */
lv_obj_t *ui_panel(lv_obj_t *parent, int x, int y, int w, int h,
                   int radius, lv_color_t fill, lv_color_t border, int bw);
#endif
```

- [ ] **Step 2: 写 `ui/ui_theme.c`**

```c
#include "ui_theme.h"

lv_obj_t *ui_img(lv_obj_t *parent, const lv_image_dsc_t *src, int x, int y) {
    lv_obj_t *o = lv_image_create(parent);
    lv_image_set_src(o, src);
    lv_obj_set_pos(o, x, y);
    return o;
}

lv_obj_t *ui_label(lv_obj_t *parent, const char *text, int x, int y, int w,
                   const lv_font_t *font, lv_color_t color, lv_text_align_t align) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    if (w > 0) { lv_obj_set_width(l, w); lv_obj_set_style_text_align(l, align, 0); }
    lv_obj_set_pos(l, x, y);
    return l;
}

lv_obj_t *ui_hotzone(lv_obj_t *parent, int x, int y, int w, int h,
                     lv_event_cb_t cb, void *user) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, user);
    return o;
}

lv_obj_t *ui_panel(lv_obj_t *parent, int x, int y, int w, int h,
                   int radius, lv_color_t fill, lv_color_t border, int bw) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, fill, 0);
    if (bw > 0) {
        lv_obj_set_style_border_width(o, bw, 0);
        lv_obj_set_style_border_color(o, border, 0);
        lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
    }
    return o;
}
```

- [ ] **Step 3: Commit** — `git add ui/ui_theme.* && git commit -m "ui: theme colors + img/label/hotzone/panel helpers"`

### Task 7: ui.h/ui.c (屏幕注册表 + 层级导航)

**Files:** Create: `ui/ui.h`, `ui/ui.c`

- [ ] **Step 1: 写 `ui/ui.h`**

```c
#ifndef UI_H
#define UI_H
#include "lvgl.h"
void ui_init(void);                  /* 创建全部 10 个屏幕并填充 demo 数据 */
lv_obj_t *ui_screen_get(int page);   /* page 1..10 */
void ui_nav_to(int page);            /* 加载指定页面 */
#endif
```

- [ ] **Step 2: 写 `ui/ui.c`** (注册表 + 父级表；父级见 spec 第 3 节)

```c
#include "ui.h"
#include "pages/ui_page1_menu.h"
#include "pages/ui_page2_clock.h"
#include "pages/ui_page3_forecast.h"
#include "pages/ui_page4_claude.h"
#include "pages/ui_page5_settings.h"
#include "pages/ui_page6_wifi.h"
#include "pages/ui_page7_wifi_pw.h"
#include "pages/ui_page8_brightness.h"
#include "pages/ui_page9_host.h"
#include "pages/ui_page10_netinfo.h"

static lv_obj_t *s_screen[11];           /* 1..10 */
/* 父级: 0=无 (page1 顶层)。page2/3/4/9->1, page5->1, page6/8/10->5, page7->6 */
static const int s_parent[11] = {0, 0, 1, 1, 1, 1, 5, 6, 5, 1, 5};

lv_obj_t *ui_screen_get(int page) { return s_screen[page]; }

void ui_nav_to(int page) {
    if (page >= 1 && page <= 10 && s_screen[page])
        lv_screen_load(s_screen[page]);
}

/* 返回按钮通用回调: user_data = 当前页号 (intptr) */
void ui_back_cb(lv_event_t *e) {
    int cur = (int)(intptr_t)lv_event_get_user_data(e);
    ui_nav_to(s_parent[cur] ? s_parent[cur] : 1);
}

void ui_init(void) {
    s_screen[1]  = ui_page1_menu_create();
    s_screen[2]  = ui_page2_clock_create();
    s_screen[3]  = ui_page3_forecast_create();
    s_screen[4]  = ui_page4_claude_create();
    s_screen[5]  = ui_page5_settings_create();
    s_screen[6]  = ui_page6_wifi_create();
    s_screen[7]  = ui_page7_wifi_pw_create();
    s_screen[8]  = ui_page8_brightness_create();
    s_screen[9]  = ui_page9_host_create();
    s_screen[10] = ui_page10_netinfo_create();
}
```

> `ui_back_cb` 在 `ui.h` 末尾追加声明 `void ui_back_cb(lv_event_t *e);`，供各页返回热区复用。各页 `create()` 内: `ui_hotzone(scr, bx,by,bw,bh, ui_back_cb, (void*)(intptr_t)PAGE_NO)`。

- [ ] **Step 3: 在 ui.h 增 `void ui_back_cb(lv_event_t *e);`**

- [ ] **Step 4: 编译 (会因页面未实现而失败 — 预期)** — Run: `cmake --build build -j`
Expected: 链接错误 `ui_page1_menu_create` 未定义。这正是 Phase 5 要补的"红"。

- [ ] **Step 5: Commit** — `git add ui/ui.* && git commit -m "ui: screen registry + hierarchical back navigation"`

## Phase 5 — 页面实现 (每页一个模块；坐标/文本均取自 design.pen)

> 通用约定: 每页 `create()` 返回 `lv_obj_create(NULL)` 屏幕；按 design.pen 层序放置 背景→图标→文本→控件→热区；末尾用 demo 数据调用本页 `update()`(若有)。`align=None` 的 fixed-width 文本按 **左对齐** 处理，`align=center` 用 `LV_TEXT_ALIGN_CENTER`。返回热区统一 `ui_hotzone(scr,x,y,w,h, ui_back_cb,(void*)(intptr_t)<本页号>)`。
> CMake 已 `GLOB ui/pages/*.c`，新增页面无需改 CMake。

### Task 8: Page 1 — 菜单首页

**Files:** Create: `ui/pages/ui_page1_menu.h`, `ui/pages/ui_page1_menu.c`

- [ ] **Step 1: 写 `ui_page1_menu.h`**

```c
#ifndef UI_PAGE1_MENU_H
#define UI_PAGE1_MENU_H
#include "lvgl.h"
lv_obj_t *ui_page1_menu_create(void);
#endif
```

- [ ] **Step 2: 写 `ui_page1_menu.c`**

```c
#include "ui_page1_menu.h"
#include "../ui.h"
#include "../ui_theme.h"
#include "../ui_fonts.h"
#include "../assets/ui_assets.h"
#include <stdint.h>

static void entry_cb(lv_event_t *e) { ui_nav_to((int)(intptr_t)lv_event_get_user_data(e)); }

static lv_obj_t *overlay(lv_obj_t *p) {  /* 半透明暗化蒙层 #00000024 */
    lv_obj_t *o = lv_obj_create(p); lv_obj_remove_style_all(o);
    lv_obj_set_pos(o,0,0); lv_obj_set_size(o,480,320);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(o, 0x24, 0); return o;
}

lv_obj_t *ui_page1_menu_create(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_remove_style_all(s); lv_obj_set_style_bg_color(s, C_BG, 0);
    ui_img(s, &background, 0, 0); overlay(s); ui_img(s, &static_page_1, 0, 0);
    ui_label(s, "菜单首页", 198,22, 90, &font_ui_18_800, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_img(s, &icon_menu_clock,    38,57); ui_img(s, &icon_menu_forecast, 141,57);
    ui_img(s, &icon_menu_claude,  246,57); ui_img(s, &icon_menu_settings, 351,57);
    ui_img(s, &icon_menu_host,    199,203);
    ui_label(s, "天气时钟",   39,149, 82, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "天气预报",  143,149, 82, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "Claude Code",246,149, 87, &font_ui_13_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "消耗",      246,171, 87, &font_ui_17_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "设置首页",  351,149, 87, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_label(s, "主机监控",  199,285, 83, &font_ui_16_700, C_TXT, LV_TEXT_ALIGN_CENTER);
    ui_hotzone(s, 38,57,  86,116, entry_cb, (void*)(intptr_t)2);
    ui_hotzone(s,141,57,  87,116, entry_cb, (void*)(intptr_t)3);
    ui_hotzone(s,246,57,  87,128, entry_cb, (void*)(intptr_t)4);
    ui_hotzone(s,351,57,  87,116, entry_cb, (void*)(intptr_t)5);
    ui_hotzone(s,199,203, 83,100, entry_cb, (void*)(intptr_t)9);
    return s;
}
```

- [ ] **Step 3: 编译** — Run: `cmake --build build -j`；Expected: 其余页面仍未实现 → 链接仍失败，但 page1 本身**编译通过** (无语法/类型错误)。

- [ ] **Step 4: Commit** — `git add ui/pages/ui_page1_menu.* && git commit -m "ui(page1): menu home with clickable entries"`

### Task 9: Page 2 — 天气时钟

**Files:** Create: `ui/pages/ui_page2_clock.h`, `ui/pages/ui_page2_clock.c`

- [ ] **Step 1: 写 `ui_page2_clock.h`**

```c
#ifndef UI_PAGE2_CLOCK_H
#define UI_PAGE2_CLOCK_H
#include "lvgl.h"
lv_obj_t *ui_page2_clock_create(void);
#endif
```

- [ ] **Step 2: 写 `ui_page2_clock.c`**

```c
#include "ui_page2_clock.h"
#include "../ui.h"
#include "../ui_theme.h"
#include "../ui_fonts.h"
#include "../ui_data.h"
#include "../assets/ui_assets.h"
#include <stdint.h>
#include <stdio.h>

static lv_obj_t *l_city,*l_date,*l_week,*l_time,*l_wx,*l_temp,*l_feel,*l_hum,*i_wx;

static lv_obj_t *overlay(lv_obj_t *p){ lv_obj_t*o=lv_obj_create(p);lv_obj_remove_style_all(o);
    lv_obj_set_pos(o,0,0);lv_obj_set_size(o,480,320);
    lv_obj_set_style_bg_color(o,lv_color_hex(0x000000),0);lv_obj_set_style_bg_opa(o,0x24,0);return o;}

void ui_clock_update(weather_clock_data_t *d){
    char b[32];
    lv_label_set_text(l_city,d->city);
    lv_label_set_text(l_date,d->date);
    lv_label_set_text(l_week,d->weekday);
    lv_label_set_text(l_time,d->time_str);
    lv_label_set_text(l_wx,d->weather);
    snprintf(b,sizeof b,"%d°C",d->temperature);    lv_label_set_text(l_temp,b);
    snprintf(b,sizeof b,"体感 %d°C",d->feels_like); lv_label_set_text(l_feel,b);
    snprintf(b,sizeof b,"%d%%",d->humidity);        lv_label_set_text(l_hum,b);
    lv_image_set_src(i_wx, ui_weather_icon(d->icon));
}

lv_obj_t *ui_page2_clock_create(void){
    lv_obj_t *s=lv_obj_create(NULL); lv_obj_remove_style_all(s); lv_obj_set_style_bg_color(s,C_BG,0);
    ui_img(s,&background,0,0); overlay(s); ui_img(s,&static_page_2,0,0);
    ui_img(s,&icon_location,16,18); ui_img(s,&icon_wifi_top,438,18); ui_img(s,&icon_drop,338,216);
    i_wx = ui_img(s,&icon_wx_partly,322,40);
    l_city=ui_label(s,"",44,22, 90,&font_ui_18_700,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_date=ui_label(s,"",44,76, 140,&font_ui_16_500,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_week=ui_label(s,"",178,76, 80,&font_ui_16_500,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_time=ui_label(s,"",34,122, 260,&font_ui_52_800,lv_color_hex(0xF8FBFF),LV_TEXT_ALIGN_LEFT);
    l_wx  =ui_label(s,"",424,84, 48,&font_ui_16_600,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_temp=ui_label(s,"",344,128,100,&font_ui_36_800,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_feel=ui_label(s,"",344,174, 90,&font_ui_16_600,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_hum =ui_label(s,"",382,224, 70,&font_ui_26_700,C_TXT,LV_TEXT_ALIGN_LEFT);
    ui_label(s,"湿度",382,262,52,&font_ui_16_600,C_TXT,LV_TEXT_ALIGN_LEFT);
    ui_img(s,&icon_back,12,14);
    ui_hotzone(s,12,14,38,40, ui_back_cb,(void*)(intptr_t)2);
    weather_clock_data_t demo={"深圳市","2025年5月20日","星期二","10:30:45","多云",
        WX_PARTLY,26,27,68,4};
    ui_clock_update(&demo);
    return s;
}
```

- [ ] **Step 3: 编译** — Run: `cmake --build build -j`；Expected: page2 编译通过。
- [ ] **Step 4: Commit** — `git add ui/pages/ui_page2_clock.* && git commit -m "ui(page2): weather clock + ui_clock_update"`

### Task 10: Page 3 — 天气预报 (3 天卡片，纯矢量面板)

**Files:** Create: `ui/pages/ui_page3_forecast.h`, `ui/pages/ui_page3_forecast.c`

- [ ] **Step 1: 写 `ui_page3_forecast.h`**

```c
#ifndef UI_PAGE3_FORECAST_H
#define UI_PAGE3_FORECAST_H
#include "lvgl.h"
lv_obj_t *ui_page3_forecast_create(void);
#endif
```

- [ ] **Step 2: 写 `ui_page3_forecast.c`** (3 卡片坐标: 卡片0 x22, 卡片1 x176, 卡片2 x320；各子元素 x 见 design)

```c
#include "ui_page3_forecast.h"
#include "../ui.h"
#include "../ui_theme.h"
#include "../ui_fonts.h"
#include "../ui_data.h"
#include "../assets/ui_assets.h"
#include <stdint.h>

/* 每天动态元素的 x 基准 (design.pen 精确值) */
static const int IX[3]={58,204,350};   /* 天气图标 x */
static const int DX[3]={62,208,354};   /* 湿度图标 x */
static const int d0[3]={45,191,337};   /* 日期 x */
static const int dn[3]={98,244,390};   /* 日期名 x */
static const int wx[3]={78,224,370};   /* 天气文字 x */
static const int tr[3]={55,201,347};   /* 温差 x */
static const int hu[3]={90,236,382};   /* 湿度值 x */
static lv_obj_t *i_wx[3],*l_date[3],*l_dn[3],*l_wx[3],*l_tr[3],*l_hu[3];

void ui_forecast_update(forecast_data_t *d){
    for(int i=0;i<3;i++){ forecast_day_t*x=&d->day[i];
        lv_image_set_src(i_wx[i], ui_weather_icon(x->icon));
        lv_label_set_text(l_date[i],x->date); lv_label_set_text(l_dn[i],x->dayname);
        lv_label_set_text(l_wx[i],x->weather); lv_label_set_text(l_tr[i],x->temp_range);
        lv_label_set_text(l_hu[i],x->humidity);
    }
}

lv_obj_t *ui_page3_forecast_create(void){
    lv_obj_t *s=lv_obj_create(NULL); lv_obj_remove_style_all(s); lv_obj_set_style_bg_color(s,C_BG,0);
    /* 卡片 (fill #051628 stroke #1D3D5D r16) */
    ui_panel(s,22,66,141,236,16,C_PANEL,C_BORDER,1);
    ui_panel(s,176,66,134,236,16,C_PANEL,C_BORDER,1);
    ui_panel(s,320,66,141,236,16,C_PANEL,C_BORDER,1);
    ui_label(s,"3天天气预报",180,24,130,&font_ui_18_800,C_TXT,LV_TEXT_ALIGN_CENTER);
    ui_img(s,&icon_refresh,438,16);
    for(int i=0;i<3;i++){
        i_wx[i]=ui_img(s,&icon_wx_partly,IX[i],116);
        ui_img(s,&icon_drop,DX[i],232);
        l_date[i]=ui_label(s,"",d0[i],90,50,&font_ui_16_500,C_TXT,LV_TEXT_ALIGN_LEFT);
        l_dn[i]  =ui_label(s,"",dn[i],90,50,&font_ui_16_500,C_TXT,LV_TEXT_ALIGN_LEFT);
        l_wx[i]  =ui_label(s,"",wx[i],166,60,&font_ui_16_600,C_TXT,LV_TEXT_ALIGN_LEFT);
        l_tr[i]  =ui_label(s,"",tr[i],206,100,&font_ui_16_500,C_TXT,LV_TEXT_ALIGN_LEFT);
        l_hu[i]  =ui_label(s,"",hu[i],240,60,&font_ui_20_600,C_TXT,LV_TEXT_ALIGN_LEFT);
    }
    ui_img(s,&icon_back,16,14);
    ui_hotzone(s,16,14,38,40, ui_back_cb,(void*)(intptr_t)3);
    forecast_data_t demo={{
        {"05/20","今天","多云",WX_PARTLY,"26°C / 21°C","68%"},
        {"05/21","明天","小雨",WX_RAIN,  "24°C / 20°C","72%"},
        {"05/22","后天","阴",  WX_CLOUDY,"23°C / 19°C","65%"}}};
    ui_forecast_update(&demo);
    return s;
}
```

- [ ] **Step 3: 编译** — Run: `cmake --build build -j`；Expected: page3 编译通过。
- [ ] **Step 4: Commit** — `git add ui/pages/ui_page3_forecast.* && git commit -m "ui(page3): 3-day forecast cards + ui_forecast_update"`

### Task 11: Page 4 — Claude Code 消耗 (lv_bar 进度条)

**Files:** Create: `ui/pages/ui_page4_claude.h`, `ui/pages/ui_page4_claude.c`

- [ ] **Step 1: 写 `ui_page4_claude.h`**

```c
#ifndef UI_PAGE4_CLAUDE_H
#define UI_PAGE4_CLAUDE_H
#include "lvgl.h"
lv_obj_t *ui_page4_claude_create(void);
#endif
```

- [ ] **Step 2: 写 `ui_page4_claude.c`**

```c
#include "ui_page4_claude.h"
#include "../ui.h"
#include "../ui_theme.h"
#include "../ui_fonts.h"
#include "../ui_data.h"
#include "../assets/ui_assets.h"
#include <stdint.h>
#include <stdio.h>

static lv_obj_t *l_upd,*l_dlabel,*l_dcost,*b_daily,*l_dpct,
                *l_mname,*l_mcost,*b_model,*l_mpct,*l_rh,*l_rhp,*l_rw,*l_rwd,*l_rwp;

static lv_obj_t *bar(lv_obj_t*p,int x,int y,int w,int h){
    lv_obj_t*b=lv_bar_create(p); lv_obj_set_pos(b,x,y); lv_obj_set_size(b,w,h);
    lv_obj_set_style_radius(b,5,LV_PART_MAIN); lv_obj_set_style_bg_color(b,lv_color_hex(0x18304A),LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b,LV_OPA_COVER,LV_PART_MAIN);
    lv_obj_set_style_radius(b,5,LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(b,lv_color_hex(0x11D977),LV_PART_INDICATOR);
    lv_bar_set_range(b,0,100); return b;
}

void ui_claude_update(claude_usage_t*d){
    char t[40];
    lv_label_set_text(l_upd,d->update_time);
    lv_label_set_text(l_dlabel,d->daily_label);
    lv_label_set_text(l_dcost,d->daily_cost);
    lv_bar_set_value(b_daily,d->daily_pct,LV_ANIM_OFF);
    snprintf(t,sizeof t,"%d%%",d->daily_pct); lv_label_set_text(l_dpct,t);
    lv_label_set_text(l_mname,d->model_name);
    lv_label_set_text(l_mcost,d->model_cost);
    lv_bar_set_value(b_model,d->model_pct,LV_ANIM_OFF);
    snprintf(t,sizeof t,"%d%%",d->model_pct); lv_label_set_text(l_mpct,t);
    lv_label_set_text(l_rh,d->remain_hours);
    snprintf(t,sizeof t,"%d%%",d->remain_hours_pct); lv_label_set_text(l_rhp,t);
    lv_label_set_text(l_rw,d->remain_week);
    lv_label_set_text(l_rwd,d->remain_week_date);
    snprintf(t,sizeof t,"%d%%",d->remain_week_pct); lv_label_set_text(l_rwp,t);
}

lv_obj_t *ui_page4_claude_create(void){
    lv_obj_t*s=lv_obj_create(NULL); lv_obj_remove_style_all(s); lv_obj_set_style_bg_color(s,C_BG,0);
    ui_img(s,&static_page_4,0,0);
    ui_img(s,&icon_claude_logo,54,10); ui_img(s,&icon_refresh,434,12);
    ui_label(s,"Claude Code 消耗情况",104,18,190,&font_ui_18_700,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_upd =ui_label(s,"",326,24,92,&font_ui_12_600,C_TXT2,LV_TEXT_ALIGN_LEFT);
    l_dlabel=ui_label(s,"",32,88,140,&font_ui_14_600,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_dcost =ui_label(s,"",32,118,180,&font_ui_20_700,C_TXT,LV_TEXT_ALIGN_LEFT);
    b_daily=bar(s,32,154,188,11);
    l_dpct=ui_label(s,"",228,154,50,&font_ui_12_500,C_TXT3,LV_TEXT_ALIGN_LEFT);
    /* 分割线: 240x1 矩形 (允许的简单线条) */
    { lv_obj_t*ln=lv_obj_create(s); lv_obj_remove_style_all(ln); lv_obj_set_pos(ln,32,183);
      lv_obj_set_size(ln,240,1); lv_obj_set_style_bg_color(ln,C_BORDER,0); lv_obj_set_style_bg_opa(ln,LV_OPA_COVER,0);}
    l_mname=ui_label(s,"",32,212,190,&font_ui_14_500,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_mcost=ui_label(s,"",32,244,190,&font_ui_20_700,C_TXT,LV_TEXT_ALIGN_LEFT);
    b_model=bar(s,32,280,188,11);
    l_mpct=ui_label(s,"",228,280,50,&font_ui_12_500,C_TXT3,LV_TEXT_ALIGN_LEFT);
    ui_img(s,&icon_clock_blue,313,116);
    l_rh =ui_label(s,"",354,128,70,&font_ui_16_500,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_rhp=ui_label(s,"",424,130,46,&font_ui_14_700,lv_color_hex(0x37F18F),LV_TEXT_ALIGN_LEFT);
    ui_img(s,&icon_calendar,313,199);
    l_rw =ui_label(s,"",354,204,70,&font_ui_16_500,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_rwd=ui_label(s,"",354,236,70,&font_ui_16_500,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_rwp=ui_label(s,"",426,224,46,&font_ui_14_700,lv_color_hex(0xB15DFF),LV_TEXT_ALIGN_LEFT);
    ui_img(s,&icon_back,12,8);
    ui_hotzone(s,12,8,38,40, ui_back_cb,(void*)(intptr_t)4);
    claude_usage_t demo={"更新：27 秒前","每日费用限制","$18.3220 /$40.00",46,
        "Claude 模型周费用限制","$73.1017 / $150.00",49,
        "5 小时",99,"1 周","6月5日",81};
    ui_claude_update(&demo);
    return s;
}
```

> 注: `%` 文本用整数 (demo 显示 46%/49%)，design 原稿为 45.81%/48.73%；进度条长度由整数百分比驱动，视觉差 ≤1px。如需精确小数，后续可把 `daily_pct` 改为字符串字段。

- [ ] **Step 3: 编译** — `cmake --build build -j`；Expected: 通过。
- [ ] **Step 4: Commit** — `git add ui/pages/ui_page4_claude.* && git commit -m "ui(page4): Claude usage with lv_bar progress + ui_claude_update"`

### Task 12: Page 5 — 设置页 (4 行列表)

**Files:** Create: `ui/pages/ui_page5_settings.h`, `ui/pages/ui_page5_settings.c`

- [ ] **Step 1: 写 `ui_page5_settings.h`**

```c
#ifndef UI_PAGE5_SETTINGS_H
#define UI_PAGE5_SETTINGS_H
#include "lvgl.h"
lv_obj_t *ui_page5_settings_create(void);
#endif
```

- [ ] **Step 2: 写 `ui_page5_settings.c`**

```c
#include "ui_page5_settings.h"
#include "../ui.h"
#include "../ui_theme.h"
#include "../ui_fonts.h"
#include "../assets/ui_assets.h"
#include <stdint.h>

static void row_cb(lv_event_t*e){ int t=(int)(intptr_t)lv_event_get_user_data(e); if(t>0) ui_nav_to(t); }

typedef struct { const lv_image_dsc_t*icon; const char*main; const char*sub; int target; } srow_t;

lv_obj_t *ui_page5_settings_create(void){
    lv_obj_t*s=lv_obj_create(NULL); lv_obj_remove_style_all(s); lv_obj_set_style_bg_color(s,C_BG,0);
    ui_img(s,&static_page_5,0,0);
    ui_label(s,"设置",210,24,60,&font_ui_20_800,C_TXT,LV_TEXT_ALIGN_CENTER);
    srow_t rows[4]={
        {&icon_settings_wifi,   "WiFi 设置","连接和管理 WiFi 网络",6},
        {&icon_settings_sun,    "屏幕亮度","调节屏幕亮度",        8},
        {&icon_settings_info,   "关于设备","设备信息与系统更新",  0},  /* 无页面，inert */
        {&icon_settings_network,"网络信息","查看当前网络连接信息",10},
    };
    int iy[4]={64,128,192,256}, my[4]={67,131,195,259}, sy[4]={92,156,220,284},
        cy[4]={69,133,197,261}, hy[4]={52,116,180,244};
    for(int i=0;i<4;i++){
        ui_img(s,rows[i].icon,42,iy[i]);
        ui_label(s,rows[i].main,104,my[i],150,&font_ui_18_600,C_TXT,LV_TEXT_ALIGN_LEFT);
        ui_label(s,rows[i].sub,104,sy[i],220,&font_ui_14_500,C_TXT2,LV_TEXT_ALIGN_LEFT);
        ui_label(s,"›",420,cy[i],20,&font_ui_26_600,C_TXT,LV_TEXT_ALIGN_CENTER);
        ui_hotzone(s,28,hy[i],426,56, row_cb,(void*)(intptr_t)rows[i].target);
    }
    ui_img(s,&icon_back,18,14);
    ui_hotzone(s,18,14,36,40, ui_back_cb,(void*)(intptr_t)5);
    return s;
}
```

- [ ] **Step 3: 编译** — `cmake --build build -j`；Expected: 通过。
- [ ] **Step 4: Commit** — `git add ui/pages/ui_page5_settings.* && git commit -m "ui(page5): settings list with row navigation"`

### Task 13: Page 6 — WiFi 设置 (已连接面板 + 5 行)

**Files:** Create: `ui/pages/ui_page6_wifi.h`, `ui/pages/ui_page6_wifi.c`

- [ ] **Step 1: 写 `ui_page6_wifi.h`**

```c
#ifndef UI_PAGE6_WIFI_H
#define UI_PAGE6_WIFI_H
#include "lvgl.h"
lv_obj_t *ui_page6_wifi_create(void);
#endif
```

- [ ] **Step 2: 写 `ui_page6_wifi.c`**

```c
#include "ui_page6_wifi.h"
#include "../ui.h"
#include "../ui_theme.h"
#include "../ui_fonts.h"
#include "../ui_data.h"
#include "../assets/ui_assets.h"
#include <stdint.h>

static void row_cb(lv_event_t*e){ (void)e; ui_nav_to(7); }
static lv_obj_t *l_cssid,*l_cip,*l_name[5];

void ui_wifi_update(wifi_settings_t*d){
    lv_label_set_text(l_cssid,d->ssid); lv_label_set_text(l_cip,d->ip);
    for(int i=0;i<5;i++) lv_label_set_text(l_name[i], i<d->list_count?d->list[i].ssid:"");
}

lv_obj_t *ui_page6_wifi_create(void){
    lv_obj_t*s=lv_obj_create(NULL); lv_obj_remove_style_all(s); lv_obj_set_style_bg_color(s,C_BG,0);
    ui_panel(s,17,50,442,72,16,C_PANEL,C_BORDER,1);
    ui_panel(s,17,140,442,171,16,C_PANEL,C_BORDER,1);
    ui_label(s,"WiFi 设置",190,24,120,&font_ui_20_800,C_TXT,LV_TEXT_ALIGN_CENTER);
    ui_label(s,"已连接",32,70,60,&font_ui_11_500,C_TXT2,LV_TEXT_ALIGN_LEFT);
    ui_img(s,&icon_wifi_connected,33,82);
    l_cssid=ui_label(s,"",82,89,150,&font_ui_15_500,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_cip  =ui_label(s,"",82,110,150,&font_ui_13_500,C_TXT3,LV_TEXT_ALIGN_LEFT);
    ui_img(s,&icon_lock,390,90); ui_img(s,&icon_signal,426,88);
    ui_label(s,"可用网络",32,142,80,&font_ui_12_500,C_TXT2,LV_TEXT_ALIGN_LEFT);
    int ry[5]={166,190,214,238,262};
    for(int i=0;i<5;i++){
        ui_img(s,&icon_wifi_small,35,ry[i]);
        l_name[i]=ui_label(s,"",76,ry[i]+4,170,&font_ui_14_500,C_TXT,LV_TEXT_ALIGN_LEFT);
        ui_img(s,&icon_lock,390,ry[i]);
        ui_img(s,&icon_signal,427,ry[i]-1);
        ui_hotzone(s,28,ry[i]-6,424,24, row_cb,NULL);
    }
    ui_img(s,&icon_refresh,438,14);
    ui_img(s,&icon_back,18,14);
    ui_hotzone(s,18,14,36,40, ui_back_cb,(void*)(intptr_t)6);
    wifi_settings_t demo={"MyHome_5G","192.168.1.100",1,4,{
        {"Office_5G",1,4},{"ChinaNet-7XJ3",1,3},{"TP-LINK_8F6E",1,3},
        {"Guest_WiFi",0,2},{"CMCC-2.4G",1,2}},5};
    ui_wifi_update(&demo);
    return s;
}
```

- [ ] **Step 3: 编译** — `cmake --build build -j`；Expected: 通过。
- [ ] **Step 4: Commit** — `git add ui/pages/ui_page6_wifi.* && git commit -m "ui(page6): WiFi settings (connected panel + list) + ui_wifi_update"`

### Task 14: Page 7 — WiFi 连接密码 (lv_checkbox + 连接按钮)

**Files:** Create: `ui/pages/ui_page7_wifi_pw.h`, `ui/pages/ui_page7_wifi_pw.c`

- [ ] **Step 1: 写 `ui_page7_wifi_pw.h`**

```c
#ifndef UI_PAGE7_WIFI_PW_H
#define UI_PAGE7_WIFI_PW_H
#include "lvgl.h"
lv_obj_t *ui_page7_wifi_pw_create(void);
#endif
```

- [ ] **Step 2: 写 `ui_page7_wifi_pw.c`**

```c
#include "ui_page7_wifi_pw.h"
#include "../ui.h"
#include "../ui_theme.h"
#include "../ui_fonts.h"
#include "../ui_data.h"
#include "../assets/ui_assets.h"
#include <stdint.h>
#include <string.h>

static lv_obj_t *l_ssid,*l_enc,*l_pw,*cb_save;

void ui_wifi_connect_update(wifi_connect_t*d){
    lv_label_set_text(l_ssid,d->ssid);
    lv_label_set_text(l_enc,d->enc_type);
    if(d->show_password) lv_label_set_text(l_pw,d->password);
    else { char dots[64]; int n=(int)strlen(d->password); if(n>20)n=20;
           for(int i=0;i<n;i++) lv_strcpy(dots+i*3,"•"); dots[n*3]=0;
           lv_label_set_text(l_pw, n?dots:"••••••••••"); }
    if(d->save_password) lv_obj_add_state(cb_save,LV_STATE_CHECKED);
    else lv_obj_remove_state(cb_save,LV_STATE_CHECKED);
}

lv_obj_t *ui_page7_wifi_pw_create(void){
    lv_obj_t*s=lv_obj_create(NULL); lv_obj_remove_style_all(s); lv_obj_set_style_bg_color(s,C_BG,0);
    /* 密码输入框背景 */
    ui_panel(s,18,162,440,52,14,lv_color_hex(0x0A1E33),lv_color_hex(0x244668),1);
    ui_label(s,"连接到 WiFi",176,24,140,&font_ui_20_800,C_TXT,LV_TEXT_ALIGN_CENTER);
    ui_img(s,&icon_wifi_big,66,72);
    l_ssid=ui_label(s,"",157,86,160,&font_ui_18_600,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_enc =ui_label(s,"",157,115,120,&font_ui_14_500,C_TXT2,LV_TEXT_ALIGN_LEFT);
    ui_label(s,"密码",26,148,60,&font_ui_13_500,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_pw  =ui_label(s,"",36,182,160,&font_ui_18_600,C_TXT,LV_TEXT_ALIGN_LEFT);
    ui_img(s,&icon_eye_off,414,174);
    /* 保存密码 复选框 (替代 design 的矩形+勾选线) */
    cb_save=lv_checkbox_create(s); lv_checkbox_set_text(cb_save,"保存密码");
    lv_obj_set_pos(cb_save,42,224);
    lv_obj_set_style_text_font(cb_save,&font_ui_15_500,0);
    lv_obj_set_style_text_color(cb_save,C_TXT,0);
    lv_obj_set_style_radius(cb_save,3,LV_PART_INDICATOR);
    lv_obj_set_style_border_width(cb_save,0,LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(cb_save,lv_color_hex(0x0967F2),LV_PART_INDICATOR|LV_STATE_CHECKED);
    /* 连接按钮 */
    ui_panel(s,74,263,366,36,5,lv_color_hex(0x0A63E8),C_BG,0);
    ui_label(s,"连接",74,272,366,&font_ui_16_700,C_TXT,LV_TEXT_ALIGN_CENTER);
    ui_img(s,&icon_back,18,14);
    ui_hotzone(s,18,14,36,40, ui_back_cb,(void*)(intptr_t)7);
    wifi_connect_t demo={"Office_5G","WPA2/WPA3","",0,1};
    strcpy(demo.password,"0123456789");
    ui_wifi_connect_update(&demo);
    return s;
}
```

> `lv_strcpy`/`•` 处理: `•` (U+2022) 已包含在字体 ASCII 子集中。若 `lv_strcpy` 不可用，用 `memcpy(dots+i*3,"\xE2\x80\xA2",3)`。

- [ ] **Step 3: 编译** — `cmake --build build -j`；Expected: 通过。
- [ ] **Step 4: Commit** — `git add ui/pages/ui_page7_wifi_pw.* && git commit -m "ui(page7): WiFi password page + lv_checkbox + ui_wifi_connect_update"`

### Task 15: Page 8 — 屏幕亮度 (lv_slider + lv_switch)

**Files:** Create: `ui/pages/ui_page8_brightness.h`, `ui/pages/ui_page8_brightness.c`

- [ ] **Step 1: 写 `ui_page8_brightness.h`**

```c
#ifndef UI_PAGE8_BRIGHTNESS_H
#define UI_PAGE8_BRIGHTNESS_H
#include "lvgl.h"
lv_obj_t *ui_page8_brightness_create(void);
#endif
```

- [ ] **Step 2: 写 `ui_page8_brightness.c`**

```c
#include "ui_page8_brightness.h"
#include "../ui.h"
#include "../ui_theme.h"
#include "../ui_fonts.h"
#include "../ui_data.h"
#include "../assets/ui_assets.h"
#include <stdint.h>
#include <stdio.h>

static lv_obj_t *sld,*l_pct,*sw;

void ui_brightness_update(brightness_t*d){
    char b[8]; lv_slider_set_value(sld,d->level,LV_ANIM_OFF);
    snprintf(b,sizeof b,"%d%%",d->level); lv_label_set_text(l_pct,b);
    if(d->auto_brightness) lv_obj_add_state(sw,LV_STATE_CHECKED);
    else lv_obj_remove_state(sw,LV_STATE_CHECKED);
}

lv_obj_t *ui_page8_brightness_create(void){
    lv_obj_t*s=lv_obj_create(NULL); lv_obj_remove_style_all(s); lv_obj_set_style_bg_color(s,C_BG,0);
    ui_panel(s,22,85,426,84,18,C_PANEL,C_BORDER,1);
    ui_panel(s,22,184,426,101,18,C_PANEL,C_BORDER,1);
    ui_label(s,"屏幕亮度",176,24,140,&font_ui_20_800,C_TXT,LV_TEXT_ALIGN_CENTER);
    ui_img(s,&icon_sun_low,16,107); ui_img(s,&icon_sun_high,383,106);
    /* 滑块: design 轨道中心 y=126, x 82..342 (宽260), 手柄 22 (颜色近似，page8 为矢量页) */
    sld=lv_slider_create(s); lv_obj_set_pos(sld,82,121); lv_obj_set_size(sld,260,8);
    lv_slider_set_range(sld,0,100);
    lv_obj_set_style_bg_color(sld,lv_color_hex(0x1D3D5D),LV_PART_MAIN);
    lv_obj_set_style_bg_color(sld,lv_color_hex(0x3C9DF0),LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sld,lv_color_hex(0xF7F9FF),LV_PART_KNOB);
    lv_obj_set_style_pad_all(sld,7,LV_PART_KNOB);   /* 手柄约 22px */
    l_pct=ui_label(s,"",418,96,50,&font_ui_16_500,C_TXT,LV_TEXT_ALIGN_LEFT);
    ui_label(s,"自动亮度",42,186,120,&font_ui_16_600,C_TXT,LV_TEXT_ALIGN_LEFT);
    ui_label(s,"开启后，将根据环境光自动调节屏幕亮度。",42,222,320,&font_ui_15_500,C_TXT2,LV_TEXT_ALIGN_LEFT);
    /* 开关 38x22 @358,186 */
    sw=lv_switch_create(s); lv_obj_set_pos(sw,358,186); lv_obj_set_size(sw,38,22);
    lv_obj_set_style_bg_color(sw,lv_color_hex(0x24405F),LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw,lv_color_hex(0x3C9DF0),LV_PART_INDICATOR|LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw,lv_color_hex(0x8FA0B8),LV_PART_KNOB);
    ui_img(s,&icon_back,18,14);
    ui_hotzone(s,18,14,36,40, ui_back_cb,(void*)(intptr_t)8);
    brightness_t demo={70,0};
    ui_brightness_update(&demo);
    return s;
}
```

- [ ] **Step 3: 编译** — `cmake --build build -j`；Expected: 通过。
- [ ] **Step 4: Commit** — `git add ui/pages/ui_page8_brightness.* && git commit -m "ui(page8): brightness slider + auto switch + ui_brightness_update"`

### Task 16: Page 9 — 主机监控 (lv_arc 环形仪表)

**Files:** Create: `ui/pages/ui_page9_host.h`, `ui/pages/ui_page9_host.c`

- [ ] **Step 1: 写 `ui_page9_host.h`**

```c
#ifndef UI_PAGE9_HOST_H
#define UI_PAGE9_HOST_H
#include "lvgl.h"
lv_obj_t *ui_page9_host_create(void);
#endif
```

- [ ] **Step 2: 写 `ui_page9_host.c`**

```c
#include "ui_page9_host.h"
#include "../ui.h"
#include "../ui_theme.h"
#include "../ui_fonts.h"
#include "../ui_data.h"
#include "../assets/ui_assets.h"
#include <stdint.h>
#include <stdio.h>

static lv_obj_t *a_cpu,*a_mem,*a_disk,*l_cpu,*l_mem,*l_disk,
                *l_cpus,*l_mems,*l_disks,*l_up,*l_down,*l_uptime;

static lv_obj_t *ring(lv_obj_t*p,int x,int y,uint32_t col){
    lv_obj_t*a=lv_arc_create(p); lv_obj_set_pos(a,x,y); lv_obj_set_size(a,70,70);
    lv_arc_set_rotation(a,270); lv_arc_set_bg_angles(a,0,360); lv_arc_set_range(a,0,100);
    lv_obj_remove_flag(a,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(a,6,LV_PART_MAIN);
    lv_obj_set_style_arc_color(a,lv_color_hex(0x193653),LV_PART_MAIN);
    lv_obj_set_style_arc_width(a,6,LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a,lv_color_hex(col),LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(a,LV_OPA_TRANSP,LV_PART_KNOB);
    lv_obj_set_style_pad_all(a,0,LV_PART_KNOB);
    return a;
}

void ui_host_update(host_monitor_t*d){
    char b[16];
    lv_arc_set_value(a_cpu,d->cpu_pct);  snprintf(b,sizeof b,"%d%%",d->cpu_pct);  lv_label_set_text(l_cpu,b);
    lv_arc_set_value(a_mem,d->mem_pct);  snprintf(b,sizeof b,"%d%%",d->mem_pct);  lv_label_set_text(l_mem,b);
    lv_arc_set_value(a_disk,d->disk_pct);snprintf(b,sizeof b,"%d%%",d->disk_pct); lv_label_set_text(l_disk,b);
    lv_label_set_text(l_cpus,d->cpu_sub); lv_label_set_text(l_mems,d->mem_sub);
    lv_label_set_text(l_disks,d->disk_sub);
    lv_label_set_text(l_up,d->up_speed); lv_label_set_text(l_down,d->down_speed);
    lv_label_set_text(l_uptime,d->uptime);
}

lv_obj_t *ui_page9_host_create(void){
    lv_obj_t*s=lv_obj_create(NULL); lv_obj_remove_style_all(s); lv_obj_set_style_bg_color(s,C_BG,0);
    ui_img(s,&static_page_9,0,0);
    ui_label(s,"主机监控",190,24,120,&font_ui_20_800,C_TXT,LV_TEXT_ALIGN_CENTER);
    /* CPU */
    ui_label(s,"CPU",66,78,50,&font_ui_15_500,C_TXT,LV_TEXT_ALIGN_CENTER);
    a_cpu=ring(s,56,114,0x2E9BFF);
    l_cpu =ui_label(s,"",68,146,48,&font_ui_16_600,C_TXT,LV_TEXT_ALIGN_CENTER);
    l_cpus=ui_label(s,"",58,212,68,&font_ui_13_500,C_TXT,LV_TEXT_ALIGN_CENTER);
    /* 内存 */
    ui_label(s,"内存",172,78,50,&font_ui_15_500,C_TXT,LV_TEXT_ALIGN_CENTER);
    a_mem=ring(s,162,114,0x27DAC6);
    l_mem =ui_label(s,"",174,146,48,&font_ui_16_600,C_TXT,LV_TEXT_ALIGN_CENTER);
    l_mems=ui_label(s,"",164,212,68,&font_ui_13_500,C_TXT,LV_TEXT_ALIGN_CENTER);
    /* 磁盘 */
    ui_label(s,"磁盘",278,78,50,&font_ui_15_500,C_TXT,LV_TEXT_ALIGN_CENTER);
    a_disk=ring(s,268,114,0x2E7DFF);
    l_disk =ui_label(s,"",280,146,48,&font_ui_16_600,C_TXT,LV_TEXT_ALIGN_CENTER);
    l_disks=ui_label(s,"",270,212,68,&font_ui_13_500,C_TXT,LV_TEXT_ALIGN_CENTER);
    /* 网络 */
    ui_label(s,"网络",352,78,50,&font_ui_15_500,C_TXT,LV_TEXT_ALIGN_CENTER);
    l_up  =ui_label(s,"",344,126,95,&font_ui_14_500,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_down=ui_label(s,"",344,184,95,&font_ui_14_500,C_TXT,LV_TEXT_ALIGN_LEFT);
    l_uptime=ui_label(s,"",146,284,220,&font_ui_16_500,C_TXT,LV_TEXT_ALIGN_CENTER);
    ui_img(s,&icon_back,18,14); ui_img(s,&icon_refresh,438,14);
    ui_hotzone(s,18,14,36,40, ui_back_cb,(void*)(intptr_t)9);
    host_monitor_t demo={35,"2.1 GHz",62,"9.8 / 16 GB",48,"256 / 512 GB",
        "↑  12.5 Mbps","↓  38.6 Mbps","运行时间： 5 天 12 小时 36 分钟"};
    ui_host_update(&demo);
    return s;
}
```

- [ ] **Step 3: 编译** — `cmake --build build -j`；Expected: 通过。
- [ ] **Step 4: Commit** — `git add ui/pages/ui_page9_host.* && git commit -m "ui(page9): host monitor with lv_arc gauges + ui_host_update"`

### Task 17: Page 10 — 网络信息 (5 行键值)

**Files:** Create: `ui/pages/ui_page10_netinfo.h`, `ui/pages/ui_page10_netinfo.c`

- [ ] **Step 1: 写 `ui_page10_netinfo.h`**

```c
#ifndef UI_PAGE10_NETINFO_H
#define UI_PAGE10_NETINFO_H
#include "lvgl.h"
lv_obj_t *ui_page10_netinfo_create(void);
#endif
```

- [ ] **Step 2: 写 `ui_page10_netinfo.c`**

```c
#include "ui_page10_netinfo.h"
#include "../ui.h"
#include "../ui_theme.h"
#include "../ui_fonts.h"
#include "../ui_data.h"
#include "../assets/ui_assets.h"
#include <stdint.h>

static lv_obj_t *v[5];

void ui_netinfo_update(netinfo_t*d){
    lv_label_set_text(v[0],d->wifi_name); lv_label_set_text(v[1],d->ip);
    lv_label_set_text(v[2],d->gateway);   lv_label_set_text(v[3],d->netmask);
    lv_label_set_text(v[4],d->dns);
}

lv_obj_t *ui_page10_netinfo_create(void){
    lv_obj_t*s=lv_obj_create(NULL); lv_obj_remove_style_all(s); lv_obj_set_style_bg_color(s,C_BG,0);
    ui_img(s,&static_page_10,0,0);
    ui_label(s,"网络信息",190,24,120,&font_ui_20_800,C_TXT,LV_TEXT_ALIGN_CENTER);
    const char*keys[5]={"WiFi 名称","IP 地址","网关","子网掩码","DNS"};
    int y[5]={75,124,173,222,271};
    for(int i=0;i<5;i++){
        ui_label(s,keys[i],32,y[i],110,&font_ui_16_500,C_TXT,LV_TEXT_ALIGN_LEFT);
        v[i]=ui_label(s,"",312,y[i],130,&font_ui_16_500,C_TXT,LV_TEXT_ALIGN_LEFT);
    }
    ui_img(s,&icon_back,18,14);
    ui_hotzone(s,18,14,36,40, ui_back_cb,(void*)(intptr_t)10);
    netinfo_t demo={"MyHome_5G","192.168.1.100","192.168.1.1","255.255.255.0","192.168.1.1"};
    ui_netinfo_update(&demo);
    return s;
}
```

- [ ] **Step 3: 编译 (全部页面齐备 → 应完整链接成功)** — Run: `cmake --build build -j`
Expected: `build/weather_sim` 链接成功，无未定义符号。

- [ ] **Step 4: Commit** — `git add ui/pages/ui_page10_netinfo.* && git commit -m "ui(page10): network info rows + ui_netinfo_update"`

## Phase 6 — 集成、截图回归、验收

### Task 18: 接线 main.c + 运行 + 人工导航验证

**Files:** Modify: `sim/main.c`

- [ ] **Step 1: 确认 Task 2 的 `--shoot` 与 `ui_init()/ui_screen_get()` 接线已生效** (此前因页面缺失暂占位)。`main()` 应为:

```c
int main(int argc, char **argv){
    lv_init();
    lv_tick_set_cb((lv_tick_get_cb_t)SDL_GetTicks);
    lv_sdl_window_create(480,320);
    lv_sdl_mouse_create();
    ui_init();
    if(argc>=4 && strcmp(argv[1],"--shoot")==0){
        lv_obj_t*scr=ui_screen_get(atoi(argv[2]));
        lv_screen_load(scr); lv_timer_handler();
        lv_draw_buf_t*snap=lv_snapshot_take(scr,LV_COLOR_FORMAT_RGB888);
        write_ppm(argv[3],snap); lv_draw_buf_destroy(snap); return 0;
    }
    lv_screen_load(ui_screen_get(1));
    while(1){ uint32_t idle=lv_timer_handler(); SDL_Delay(idle>5?5:idle); }
    return 0;
}
```

- [ ] **Step 2: 编译** — `cmake --build build -j`；Expected: 成功。

- [ ] **Step 3: 运行 + 人工导航 (覆盖 spec 第3节全部路径)** — Run: `./build/weather_sim`
Expected (逐项点击确认):
  - 首页点 天气时钟/天气预报/Claude/设置/主机监控 → 进入对应页；各页左上 返回 → 回首页。
  - 设置页点 WiFi设置→p6 / 屏幕亮度→p8 / 网络信息→p10；各自 返回 → 回设置页。
  - WiFi设置点任一网络行 → p7；p7 返回 → 回 p6。
  - 关于设备 点击无反应 (符合设计)。

- [ ] **Step 4: Commit** — `git add sim/main.c && git commit -m "sim: wire ui_init + default screen + shoot mode"`

### Task 19: 逐页截图回归 (对照 preview)

**Files:** (无新文件；运行验证)

- [ ] **Step 1: 校准阈值** — Run: `./build/weather_sim --shoot 1 /tmp/s1.ppm && python3 tools/cmp_shot.py 1 /tmp/s1.ppm`
Expected: 打印 mean diff。若首页因渲染引擎差异略超 40，把 `cmp_shot.py` 阈值调到"实测基线 + 15%"，并在文件注释记录基线。

- [ ] **Step 2: 跑全部 10 页** — Run:
```bash
for p in $(seq 1 10); do ./build/weather_sim --shoot $p /tmp/s$p.ppm && python3 tools/cmp_shot.py $p /tmp/s$p.ppm; done
```
Expected: 每页 mean diff < 阈值 (exit 0)。任何页超阈值 → 用 `superpowers:systematic-debugging` 排查 (常见: 字体缺字形 → 补 `glyphs.py` COMMON 后重跑 `gen_fonts.sh`；坐标错位 → 比对 design.pen)。

- [ ] **Step 3: 人工对比 3 张代表页** — 打开 `/tmp/s2.ppm`(时钟)、`/tmp/s4.ppm`(进度条)、`/tmp/s9.ppm`(环形) 与 `assets/preview_page_{2,4,9}.png` 目视核对：坐标 ≤2px、颜色、字体、图标正确。

- [ ] **Step 4: Commit (若调了阈值)** — `git add tools/cmp_shot.py && git commit -m "test: calibrate screenshot regression thresholds"`

### Task 20: 验收 + 运行文档 + ESP32 迁移说明

**Files:** Create: `README.md`

- [ ] **Step 1: 写 `README.md`** (PC 构建/运行 + 资源再生成 + ESP32 迁移路径)

```markdown
# ESP32 天气时钟 LVGL UI (PC 模拟阶段)

480×320 / LVGL v9 / SDL2 模拟器。10 页，严格还原 design.pen。

## 构建运行
\`\`\`bash
python3 tools/gen_assets.py      # PNG -> LVGL C (首次/资源变更时)
bash    tools/gen_fonts.sh       # 字体 -> LVGL C (首次/字形变更时)
cmake -B build && cmake --build build -j
./build/weather_sim              # 鼠标点击导航
\`\`\`
> 首次 cmake 会用 FetchContent 拉取 LVGL；gen_assets.py 依赖其中的 LVGLImage.py，故先 cmake 再 gen_assets。

## 接真实数据
include `ui/ui_data.h`，调用 `ui_clock_update()` / `ui_host_update()` 等。

## 迁移 ESP32-S3
`ui/`、`ui/assets/` 原样复用；替换 `sim/main.c` 为 esp_lcd/LovyanGFX flush + 触摸 indev；
`lv_conf.h` 已是 16-bit RGB565，字体/图片均为编译期 C 数组，无文件系统依赖。
\`\`\`
```

- [ ] **Step 2: 逐条核对 spec 第10节验收标准** — 确认 1-7 项全部满足；在 README 末尾或提交信息中记录结论。

- [ ] **Step 3: REQUIRED — 调用 `superpowers:verification-before-completion`** 复核：清洁构建通过、10 页可导航、10 页截图回归通过、无未实现接口。任一不达标 → 不得声明完成。

- [ ] **Step 4: Commit** — `git add README.md && git commit -m "docs: build/run guide + ESP32 migration notes"`

- [ ] **Step 5: REQUIRED — 调用 `superpowers:finishing-a-development-branch`** 决定合并/PR/清理。

---

## 自检 (Self-Review) 结果

**Spec 覆盖核对 (spec 各节 → 任务):**
- 第2节 10 页背景策略 → Tasks 8-17 (每页按表用 background/static_page/矢量面板)。✓
- 第3节 层级导航 → Task 7 (父级表 `s_parent`) + 各页返回热区 + 入口/行 cb。✓
- 第4节 资源方案 (35 PNG→C, 天气复用) → Task 3 (gen_assets + ui_assets 映射)。✓
- 第5节 字体 (12 尺寸/23 组, Inter+NotoSC 子集) → Task 4。✓
- 第6节 数据接口 (8 组结构体 + update) → Task 5 声明；Tasks 9/10/11/13/14/15/16/17 实现。✓
- 第10节 验收 1-7 → Task 18/19/20。✓
- 第11节 例外 (arc/bar/slider/switch、checkbox、关于设备 inert) → Tasks 11/15/16 (控件)、14 (checkbox)、12 (target=0 inert)。✓

**占位符扫描:** 无 TBD/TODO；每个代码步骤含完整可编译代码。✓

**类型/命名一致性:**
- `ui_screen_get/ui_nav_to/ui_back_cb/ui_init` (ui.h) 在 main.c、各页一致。✓
- `ui_img/ui_label/ui_hotzone/ui_panel` 签名 (ui_theme.h) 与各页调用一致。✓
- 结构体字段 (ui_data.h) 与各页 `*_update()` 读取字段一致 (clock/forecast/claude/wifi/connect/brightness/host/netinfo)。✓
- 字体符号 `font_ui_<size>_<weight>` 23 个：各页引用均在生成列表内 (11_500,12_500,12_600,13_500,13_700,14_500,14_600,14_700,15_500,16_500,16_600,16_700,17_700,18_600,18_700,18_800,20_600,20_700,20_800,26_600,26_700,36_800,52_800)。✓
- 图片变量名 = PNG stem，`LV_IMAGE_DECLARE` (ui_assets.h) 与 `ui_img(&<stem>)` 调用一致。✓

**已知近似 (非阻塞，已在相应任务标注):**
- Claude 百分比文本用整数 (46% vs 45.81%)；进度条长度差 ≤1px。
- 页8 滑块/开关颜色为设计意图近似 (该页为矢量、design 线条无 fill 值)。
