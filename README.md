# ESP32 Weather LVGL UI

480x320 landscape LVGL v9 UI, generated from `design.pen` and verified with the SDL2 PC simulator.

## Build And Run

```bash
python3 tools/gen_assets.py
bash tools/gen_fonts.sh
cmake -B build
cmake --build build -j
./build/weather_sim
```

The simulator starts on page 1. Use the mouse to click menu icons and back buttons.

## Screenshot Regression

```bash
for p in $(seq 1 10); do
  ./build/weather_sim --shoot "$p" "/tmp/weather_p$p.ppm"
  python3 tools/cmp_shot.py "$p" "/tmp/weather_p$p.ppm"
done
```

The comparison uses `assets/preview_page_<N>.png` as visual references. It is a regression guard, not a pixel-perfect renderer assertion.

## Data Updates

Dynamic content is declared in `ui/ui_data.h` and updated through page-level setters:

- `ui_clock_update`
- `ui_forecast_update`
- `ui_claude_update`
- `ui_wifi_update`
- `ui_wifi_connect_update`
- `ui_brightness_update`
- `ui_host_update`
- `ui_netinfo_update`

Each page is initialized with demo data so the simulator is immediately viewable.

## ESP32-S3 Migration

Reuse `ui/` and `ui/assets/` as-is. Replace `sim/main.c` with the ESP32 display flush and touch input driver. `lv_conf.h` is already configured for 16-bit RGB565, and all images/fonts are compiled C arrays, so no filesystem dependency is required.

## Verification Snapshot

- 10 pages generated from `design.pen`.
- PNG assets are compiled as LVGL image descriptors.
- Fonts are generated as Inter + Noto Sans SC subsets.
- SDL2 simulator builds and runs locally.
- `--shoot` works for pages 1 through 10.
