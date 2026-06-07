# ESP32-S3 PlatformIO LVGL 迁移设计

- 日期: 2026-06-06
- 当前项目: `/Users/yingfu/test/esp32-weather`
- 参考硬件测试项目: `/Users/yingfu/esp32-test`
- 目标: 在当前项目内新增 ESP32-S3 PlatformIO/ESP-IDF 固件入口，把现有 LVGL UI 迁移到已调通的 4.0" 触摸屏硬件上。

## 1. 范围

只修改当前项目。`/Users/yingfu/esp32-test` 只作为参考源，不写入、不覆盖。

用户后续确认不需要保留 PC SDL 模拟器。本阶段把当前项目根目录转为 ESP32-S3 PlatformIO / ESP-IDF 工程入口。`sim/` 可继续留在目录中作为历史文件，但不会参与构建。

新增 ESP32-S3 PlatformIO 工程入口:

```text
platformio.ini
partitions.csv
src/
  CMakeLists.txt
  idf_component.yml
  main.c
  bsp_display.h
  bsp_display.c
  bsp_touch.h
  bsp_touch.c
  lvgl_port.h
  lvgl_port.c
```

现有 UI 与资源保持复用:

```text
ui/
ui/assets/
lv_conf.h
```

## 2. 硬件参数

来自 `/Users/yingfu/esp32-test/src/main.c` 和 `原理图分析记录.md`。

### LCD

- 面板: 4.0" TFT, 物理分辨率 320x480
- 驱动: ST7796
- 接口: 4-wire SPI
- ESP32-S3 SPI host: `SPI2_HOST`
- 背光: `GPIO7`, 高电平打开

| 信号 | GPIO |
|------|------|
| LCD RST | 9 |
| LCD CS | 10 |
| LCD MOSI | 11 |
| LCD SCLK | 12 |
| LCD MISO | 13 |
| LCD DC | 14 |

### Touch

- 触摸 IC: FT6336U
- I2C 地址: `0x38`
- I2C: `I2C_NUM_0`, 400 kHz

| 信号 | GPIO |
|------|------|
| SDA | 39 |
| SCL | 40 |
| INT | 41 |
| RST | 42 |

## 3. 方向选择

用户已指定使用 ESP-IDF `esp_lcd` / 社区 ST7796 组件方案。

第一版只集成:

```yaml
dependencies:
  espressif/esp_lcd_st7796: "^1.4.0"
  idf:
    version: ">=5.0"
```

不在第一版混入 `atanisoft/esp_lcd_ili9488`。`/Users/yingfu/esp32-test` 的 git 历史里有 ILI9488 尝试提交，但当前用户明确选择 ST7796 组件方案；若硬件后续证明确实需要 ILI9488，再单独做驱动切换。

## 4. 分辨率与方向

现有 UI 设计稿是 480x320 横屏。硬件物理面板是 320x480 竖屏。

ESP32 端 LVGL 配置为:

```text
LV_HOR_RES = 480
LV_VER_RES = 320
```

ST7796 面板初始化后通过 `esp_lcd_panel_swap_xy()` / `esp_lcd_panel_mirror()` 设置为横屏坐标系。第一版采用可集中调整的宏:

```c
#define LCD_LANDSCAPE_SWAP_XY true
#define LCD_LANDSCAPE_MIRROR_X true
#define LCD_LANDSCAPE_MIRROR_Y false
```

如果实机方向反了，只改这三个宏。

## 5. LVGL 显示接入

`lvgl_port.c` 负责:

1. `lv_init()`
2. 创建 480x320 display
3. 分配 DMA draw buffer
4. 注册 flush 回调
5. 注册 FT6336U touch indev
6. 启动 LVGL tick 定时器
7. 启动 LVGL task，周期调用 `lv_timer_handler()`
8. 调用现有 `ui_init()` 并加载 `ui_screen_get(1)`

### Flush

LVGL 输出 RGB565。Flush 回调把 `lv_area_t` 的像素区域写入:

```c
esp_lcd_panel_draw_bitmap(panel, x1, y1, x2 + 1, y2 + 1, color_p);
lv_display_flush_ready(disp);
```

第一版使用单缓冲或双缓冲均可，但缓冲高度固定为 40 行:

```c
#define LVGL_BUF_LINES 40
```

像素数约 `480 * 40 = 19200`，RGB565 大约 37.5 KB。优先使用 `MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL`；若内存不足，再降到 20 行。

## 6. 触摸接入

`bsp_touch.c` 复用参考项目的 FT6336U 初始化和寄存器读取:

- reset 时序: RST 低 20 ms，高后等待 200 ms
- 坐标寄存器: 从 `0x02` 读取 5 字节
- 点数: `data[0] & 0x0F`
- 原始坐标:

```c
x = ((data[1] & 0x0F) << 8) | data[2];
y = ((data[3] & 0x0F) << 8) | data[4];
```

由于 LVGL 使用横屏 480x320，而 FT6336U 原始坐标来自物理 320x480，需要坐标变换。第一版采用集中宏控制:

```c
#define TOUCH_SWAP_XY true
#define TOUCH_MIRROR_X false
#define TOUCH_MIRROR_Y true
```

如果实机触摸方向反了，只改这三个宏。

## 7. PlatformIO 配置

从 `/Users/yingfu/esp32-test/platformio.ini` 迁移核心配置:

```ini
[env:esp32-s3-devkitm-1]
platform = espressif32
board = esp32-s3-devkitm-1
framework = espidf
upload_protocol = esptool
upload_port = /dev/cu.usbmodem311401
upload_flags =
    --chip=esp32s3
    --before=no_reset
    --after=hard_reset
    --no-stub
monitor_speed = 115200
board_build.flash_size = 8MB
board_build.partitions = partitions.csv
```

当前 UI 含多张全屏图片和字体 C 数组，1MB app 分区不够。当前项目使用 8MB flash，第一版分区给 app 预留 6MB:

```csv
nvs,      data, nvs,     0x9000,   0x6000,
phy_init, data, phy,     0xf000,   0x1000,
factory,  app,  factory, 0x10000,  0x600000,
spiffs,   data, spiffs,  0x610000, 0x1F0000,
```

## 8. 构建边界

当前 `ui/` 下的页面源码是普通 C 文件，ESP-IDF 端通过 `src/CMakeLists.txt` 显式或 glob 纳入:

```cmake
../ui/*.c
../ui/pages/*.c
../ui/assets/*.c
```

`sim/main.c` 不参与 PlatformIO 构建。

ESP-IDF 端需要自己的 LVGL 配置。优先复用根目录 `lv_conf.h`，并通过 include path + `LV_CONF_INCLUDE_SIMPLE` 让 LVGL 找到它。若 SDL 宏在 ESP-IDF 下造成编译问题，改成条件宏:

```c
#ifdef ESP_PLATFORM
#define LV_USE_SDL 0
#else
#define LV_USE_SDL 1
#endif
```

## 9. 验收

本阶段验收以编译和实机可运行为目标:

1. `pio run` 构建通过。
2. 烧录后背光打开。
3. ST7796 初始化成功，屏幕显示 LVGL 菜单首页。
4. 点击首页功能入口可以切换页面。
5. 子页面左上返回按钮可返回正确父页面。
6. 触摸坐标方向正确；若不正确，只调整触摸方向宏。

PC 端 SDL 模拟器不作为本阶段验收目标。

## 10. 非目标

- 本阶段不接真实天气/API 数据。
- 本阶段不实现 WiFi 配网持久化。
- 本阶段不改 UI 设计稿布局。
- 本阶段不优化 ESP32 内存到极限；先保证可编译、可显示、可触摸。
