#!/usr/bin/env python3
"""Lightweight source checks for the dynamic XiaoZhi AI LVGL page."""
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


page_c = ROOT / "ui/pages/ui_page12_xiaozhi_ai.c"
page_h = ROOT / "ui/pages/ui_page12_xiaozhi_ai.h"
require(page_c.exists(), "ui_page12_xiaozhi_ai.c is missing")
require(page_h.exists(), "ui_page12_xiaozhi_ai.h is missing")

ui_c = read("ui/ui.c")
ui_h = read("ui/ui.h")
ui_data_h = read("ui/ui_data.h")
assets_h = read("ui/assets/ui_assets.h")
page_src = page_c.read_text(encoding="utf-8")
menu_src = read("ui/pages/ui_page1_menu.c")

require("ui_page12_xiaozhi_ai_create" in ui_c, "page 12 is not created by ui_init/ui_screen_get")
page_limit = re.search(r"page\s*>\s*(\d+)", ui_c)
require(page_limit and int(page_limit.group(1)) >= 12,
        "ui_screen_get does not allow page 12")
require("ui_xiaozhi_update" in ui_data_h, "dynamic XiaoZhi update API is missing")
require("xiaozhi_message_t" in ui_data_h, "dynamic XiaoZhi message type is missing")
require("xiaozhi_bg_decor" in assets_h, "XiaoZhi background asset declaration is missing")
require("xiaozhi_mic_voice" in assets_h, "XiaoZhi mic asset declaration is missing")
require("xiaozhi_user_avatar" in assets_h, "user avatar asset declaration is missing")
require("xiaozhi_robot_avatar" in assets_h, "robot avatar asset declaration is missing")
require("static_page_12_xiaozhi_ai" not in page_src, "page 12 must not use the static screenshot as UI")
require("ui_battery_attach" in ui_c, "shared battery attachment is missing from UI setup")
require("小智AI" in menu_src, "menu entry label for XiaoZhi AI is missing")
require(re.search(r"menu_entry\([^;]+,\s*12\s*\);", menu_src) and
        "ui_nav_to_async((int)(intptr_t)lv_event_get_user_data(e))" in menu_src,
        "menu entry does not navigate to page 12")

print("PASS: page 12 XiaoZhi AI source checks")
