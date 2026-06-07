# Repository Guidelines

## Project Structure & Module Organization

This repository contains an ESP32-S3 weather UI built with ESP-IDF, PlatformIO, and LVGL v9. Firmware entry points and board support live in `src/`, including Wi-Fi, AHT20, display, touch, and LVGL port code. Generated UI code is under `ui/`: page implementations in `ui/pages/`, compiled images and fonts in `ui/assets/`, and shared UI APIs in `ui/ui*.h`. Design inputs and visual references live in `design.pen`, `assets/`, and `preview.png`. Simulator support is in `sim/`; helper scripts are in `tools/`. `third_party/lvgl/` and `managed_components/` are dependency directories.

## Build, Test, and Development Commands

- `pio run` builds the ESP32-S3 firmware using `platformio.ini`.
- `pio run -t upload` flashes the configured board on `upload_port`.
- `pio device monitor -b 115200` opens the serial monitor.
- `python3 tools/gen_assets.py` regenerates LVGL image assets from design PNGs.
- `bash tools/gen_fonts.sh` regenerates compiled font assets.
- `cmake -B build && cmake --build build -j` builds the SDL2 simulator.
- `./build/weather_sim` runs the simulator locally.

For screenshot regression, run:

```bash
for p in $(seq 1 10); do
  ./build/weather_sim --shoot "$p" "/tmp/weather_p$p.ppm"
  python3 tools/cmp_shot.py "$p" "/tmp/weather_p$p.ppm"
done
```

## Coding Style & Naming Conventions

Use C for firmware and LVGL code with 4-space indentation. Keep module prefixes consistent: `app_*` for application services, `bsp_*` for board support, `lvgl_port_*` for LVGL integration, and `ui_page<N>_*` for page modules. Prefer `static` for file-local functions and state. Public declarations belong in matching `.h` files. Generated assets in `ui/assets/` should be updated through scripts rather than hand-edited.

## Testing Guidelines

There is no unit-test framework configured. Treat the simulator and visual comparison scripts as the main regression checks. After UI or asset changes, rebuild the simulator and compare all affected pages against `assets/preview_page_<N>.png`. Use focused interaction checks such as `python3 tools/check_page7_interaction.py` and `python3 tools/check_page8_brightness.py` when modifying those flows.

## Commit & Pull Request Guidelines

Recent commits use concise Conventional Commit-style subjects, often with scopes: `docs: design ESP32-S3 PlatformIO LVGL port`, `ui(page7): make WiFi password controls interactive`, `assets: generate LVGL C image arrays`. Follow that pattern. Pull requests should describe the behavior changed, list build or screenshot checks performed, mention any regenerated assets, and include screenshots when visual output changes.

## Security & Configuration Tips

Do not commit local Wi-Fi credentials, private API keys, or machine-specific serial ports beyond documented defaults. Keep generated build outputs such as `build/`, `.pio/`, and `*.ppm` out of commits.
