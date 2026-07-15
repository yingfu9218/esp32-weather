#!/usr/bin/env python3
"""Static regression checks for page 13 volume settings."""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


def require(condition, message):
    if not condition:
        print(f"FAIL: {message}", file=sys.stderr)
        sys.exit(1)


settings_src = read("ui/pages/ui_page5_settings.c")
ui_src = read("ui/ui.c")
page_h = ROOT / "ui/pages/ui_page13_volume.h"
page_c = ROOT / "ui/pages/ui_page13_volume.c"

require("音量设置" in settings_src, "settings page is missing the volume row label")
require("调节系统音量" in settings_src, "settings page is missing the volume row subtitle")
require("(void *)(intptr_t)rows[i].target" in settings_src, "settings rows are clickable")
require("13" in settings_src, "settings page does not navigate to page 13")
require(page_h.exists(), "ui_page13_volume.h is missing")
require(page_c.exists(), "ui_page13_volume.c is missing")

page_src = page_c.read_text(encoding="utf-8")

require("ui_page13_volume_create" in ui_src, "page 13 is not created by ui_init/ui_screen_get")
screen_size = re.search(r"s_screen\[(\d+)\]", ui_src)
require(screen_size and int(screen_size.group(1)) > 13,
        "screen array does not allow page 13")
page_limit = re.search(r"page\s*>\s*(\d+)", ui_src)
require(page_limit and int(page_limit.group(1)) >= 13,
        "ui_screen_get does not allow page 13")
parent_init = re.search(r"s_parent\[\d+\]\s*=\s*\{([^}]+)\}", ui_src, re.S)
parents = [int(value) for value in re.findall(r"\d+", parent_init.group(1))] if parent_init else []
require(len(parents) > 13 and parents[13] == 5,
        "page 13 parent navigation is not wired")
require("lv_slider_set_range(sld, 0, 100)" in page_src, "volume slider range must be 0-100")
require("LV_EVENT_VALUE_CHANGED" in page_src, "volume slider must update while dragging")
require("LV_EVENT_RELEASED" in page_src, "volume slider must commit on release")
require("自动" not in page_src, "volume detail page should not include an automatic setting")

print("PASS: page 13 volume source checks")
