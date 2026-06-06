#!/usr/bin/env python3
"""Static regression checks for page 8 brightness slider behavior."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
page = (ROOT / "ui/pages/ui_page8_brightness.c").read_text()

checks = {
    "brightness slider clamps to 5-100": "lv_slider_set_range(sld, 5, 100)" in page,
    "slider has a value-changed callback": "LV_EVENT_VALUE_CHANGED" in page and "brightness_slider_cb" in page,
    "callback reads current slider value": "lv_slider_get_value(sld)" in page,
    "callback updates percentage label": "lv_label_set_text(l_pct" in page and "brightness_label_set" in page,
}

failed = [name for name, ok in checks.items() if not ok]
if failed:
    print("Page 8 brightness checks failed:")
    for name in failed:
        print(f"- {name}")
    raise SystemExit(1)

print("Page 8 brightness checks passed.")
