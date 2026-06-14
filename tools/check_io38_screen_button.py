#!/usr/bin/env python3
"""Static regression checks for IO38 screen power button behavior."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
button_c = (ROOT / "src/app_button.c").read_text() if (ROOT / "src/app_button.c").exists() else ""
button_h = (ROOT / "src/app_button.h").read_text() if (ROOT / "src/app_button.h").exists() else ""
brightness_c = (ROOT / "src/app_brightness.c").read_text()
brightness_h = (ROOT / "src/app_brightness.h").read_text()
backlight_c = (ROOT / "src/bsp_backlight.c").read_text()
backlight_h = (ROOT / "src/bsp_backlight.h").read_text()
main_c = (ROOT / "src/main.c").read_text()
cmake = (ROOT / "src/CMakeLists.txt").read_text()

checks = {
    "button service exists": "esp_err_t app_button_init(void);" in button_h
    and "esp_err_t app_button_init(void)" in button_c,
    "IO38 is configured as input button": "#define BUTTON_PIN 38" in button_c
    and ".mode = GPIO_MODE_INPUT" in button_c
    and ".pull_up_en = GPIO_PULLUP_ENABLE" in button_c,
    "button task debounces short clicks": "BUTTON_DEBOUNCE_MS" in button_c
    and "app_brightness_toggle_screen" in button_c,
    "backlight supports true off": "void bsp_backlight_off(void);" in backlight_h
    and "void bsp_backlight_off(void)" in backlight_c
    and "ledc_set_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL, 0)" in backlight_c,
    "brightness service toggles screen power": "void app_brightness_toggle_screen(void);" in brightness_h
    and "void app_brightness_toggle_screen(void)" in brightness_c
    and "s_screen_on" in brightness_c
    and "bsp_backlight_off()" in brightness_c
    and "bsp_backlight_set(s_level)" in brightness_c,
    "button service is built and started": '"app_button.c"' in cmake
    and "#include \"app_button.h\"" in main_c
    and "app_button_init()" in main_c,
}

failed = [name for name, ok in checks.items() if not ok]
if failed:
    print("IO38 screen button checks failed:")
    for name in failed:
        print(f"- {name}")
    raise SystemExit(1)

print("IO38 screen button checks passed.")
