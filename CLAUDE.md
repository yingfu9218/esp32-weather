# CLAUDE.md
所有回复使用中文回复

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

A 480x320 landscape LVGL v9 weather/dashboard UI that runs on two targets from one shared codebase:
an **ESP32-S3 firmware** (ESP-IDF + PlatformIO) and an **SDL2 PC simulator**. All page code, images, and
fonts in `ui/` are platform-agnostic and compiled into both targets; only the entry point and drivers differ.

See `AGENTS.md` for commit/PR conventions and coding-style prefixes. This file focuses on build mechanics
and architecture not obvious from a single file.

## Two build systems share one top-level `CMakeLists.txt`

This is the most important gotcha. The repo is mid-migration from simulator to firmware, and the root
`CMakeLists.txt` is the contested file:

- **At git HEAD**, `CMakeLists.txt` is the **SDL2 simulator** project (`project(weather_sim C)`, FetchContent
  LVGL, builds `sim/main.c`).
- **In the current working tree**, it has been swapped to the **ESP-IDF** project (`include(.../project.cmake)`,
  `project(esp32_weather)`).

So `cmake -B build` builds whichever version is currently checked out. The cached `build/` dir is a simulator
build. If you need to build the simulator but the working tree has the IDF version, restore the sim CMakeLists
first (`git show HEAD:CMakeLists.txt`). Do not assume `cmake -B build` always means "the simulator."

### Firmware (ESP32-S3)

```bash
pio run                          # build firmware (platformio.ini, esp32-s3-devkitm-1, 16MB flash)
pio run -t upload                # flash via upload_port in platformio.ini
pio device monitor -b 115200     # serial monitor
```

Sources/includes are registered in `src/CMakeLists.txt`, which globs all of `ui/*.c`, `ui/pages/*.c`,
and `ui/assets/*.c`. Display panel driver is the managed component `espressif/esp_lcd_st7796`.

### Simulator (PC)

```bash
python3 tools/gen_assets.py      # regenerate ui/assets/*.c image arrays from PNGs (only if art changed)
bash   tools/gen_fonts.sh        # regenerate ui/assets/font_*.c + ui/ui_fonts.h (only if glyphs changed)
cmake -B build && cmake --build build -j
./build/weather_sim              # interactive; starts on page 1
```

Requires SDL2 (`pkg-config sdl2`) and vendored LVGL under `third_party/lvgl/` (populate with
`tools/fetch_lvgl.sh`; both CMakeLists fall back to a git clone of `release/v9.3` if absent).

## Testing — there is no unit-test framework

Regression is visual. After UI/asset changes, rebuild the simulator and run screenshot comparison:

```bash
for p in $(seq 1 10); do
  ./build/weather_sim --shoot "$p" "/tmp/weather_p$p.ppm"
  python3 tools/cmp_shot.py "$p" "/tmp/weather_p$p.ppm"
done
```

`--shoot <page> <out.ppm>` renders one frame headlessly. `cmp_shot.py` does a *sampled mean-abs pixel diff*
against `assets/preview_page_<N>.png` and fails if mean ≥ 40 — a coarse regression guard, NOT pixel-perfect.
For interaction flows use the focused checkers: `tools/check_page7_interaction.py` (WiFi password),
`tools/check_page8_brightness.py` (brightness drag).

## UI architecture

- **Navigation** (`ui/ui.c`): all screens are pre-created once in `ui_init()` into a fixed array `s_screen[12]`
  (1-indexed; page 11 is created lazily). Navigation is `lv_screen_load`. The static `s_parent[]` array encodes
  the back-button hierarchy — `ui_back_cb` reads the current page id (passed as event user_data) and loads its
  parent. Use `ui_nav_to_async` from inside event callbacks (defers via `lv_async_call`) to avoid loading a
  screen mid-event.
- **Pages** (`ui/pages/ui_page<N>_*.c`): each exports `ui_page<N>_*_create()` returning an `lv_obj_t*` screen,
  plus `static` helpers. Pages are self-contained and own their widgets.
- **Data layer** (`ui/ui_data.h`): the contract between business logic and UI. Each page has a typed struct and
  a setter (`ui_clock_update`, `ui_forecast_update`, `ui_claude_update`, `ui_wifi_update`, `ui_brightness_update`,
  `ui_host_update`, `ui_netinfo_update`, etc.). Pages initialize with demo data so the simulator is viewable
  with no backend. Firmware services in `src/` call these setters with live data.
- **Theme** (`ui/ui_theme.c`): shared colors/styles.

## Firmware layer (`src/`)

`main.c` → `app_main()` calls `lvgl_port_init()` then app services. Module prefixes:
`lvgl_port_*` (LVGL↔esp_lcd integration, dedicated FreeRTOS task + recursive mutex via `lvgl_port_lock/unlock`),
`bsp_*` (display/touch board support), `app_*` (services: `app_wifi`, `app_aht20` temp/humidity sensor,
`app_service_config` NVS-backed credentials). `flush_cb` byte-swaps RGB565 before `esp_lcd_panel_draw_bitmap`.

To bring up the firmware UI on hardware you reuse `ui/` unchanged; only `bsp_*`/`lvgl_port` need to match the
panel. `lv_conf.h` is configured for 16-bit RGB565, and all images/fonts are compiled C arrays, so there is no
filesystem dependency.

## Generated assets — never hand-edit `ui/assets/`

- **Images** (`ui/assets/<name>.c`): produced by `tools/gen_assets.py`, which runs LVGL's `LVGLImage.py` over
  source PNGs (backgrounds, `assets/static_page_*.png`, and the `icon_*` / `icon_wx_*` set) to emit RGB565A8
  C arrays. The C variable name is the PNG file stem. Declarations live in `ui/assets/ui_assets.h`.
- **Fonts** (`ui/assets/font_ui_<size>_<weight>.c` + `ui/ui_fonts.h`): produced by `tools/gen_fonts.sh`, which
  instances Inter (Latin) + Noto Sans SC (CJK) variable fonts at specific weights, then runs `lv_font_conv`
  per size/weight pair. The glyph subset comes from `tools/glyphs.py` (scans the source for used characters).
  Changing on-screen text may require adding glyphs there and regenerating.
- Source art lives in `assets/` and the design source `design.pen`; icon PNGs are regenerated by `gen_icons.py`
  / `gen_weather_icons.py` (PIL supersampling). `render_pen.py` renders `design.pen` for visual verification.

To change UI art or text: edit the source PNG/glyphs → rerun the generator → rebuild. Editing the generated
`.c` directly will be overwritten.
