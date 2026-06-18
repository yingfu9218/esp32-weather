#!/usr/bin/env python3
"""Static regression check for XiaoZhi chat message font."""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
page_src = (ROOT / "ui/pages/ui_page12_xiaozhi_ai.c").read_text(encoding="utf-8")

if "const lv_font_t *font = &font_ui_14_500;" not in page_src:
    print("FAIL: XiaoZhi chat message body must use font_ui_14_500", file=sys.stderr)
    sys.exit(1)

print("PASS: XiaoZhi chat font source check")
