#!/usr/bin/env python3
"""Static regression checks for page 7 password interactions."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
page = (ROOT / "ui/pages/ui_page7_wifi_pw.c").read_text()
main = (ROOT / "sim/main.c").read_text()

checks = {
    "password input uses lv_textarea": "lv_textarea_create" in page,
    "password mode can be toggled": "lv_textarea_set_password_mode" in page and "toggle_password_cb" in page,
    "eye icon is clickable": "icon_eye_off" in page and "toggle_password_cb" in page,
    "connect button click changes state": "connect_cb" in page and "正在连接" in page,
    "SDL keyboard input is enabled": "lv_sdl_keyboard_create" in main,
}

failed = [name for name, ok in checks.items() if not ok]
if failed:
    print("Page 7 interaction checks failed:")
    for name in failed:
        print(f"- {name}")
    raise SystemExit(1)

print("Page 7 interaction checks passed.")
