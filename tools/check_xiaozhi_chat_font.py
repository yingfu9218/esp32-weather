#!/usr/bin/env python3
"""Static regression check for XiaoZhi chat message font.

The chat body renders arbitrary speech-to-text, so its font must be one of
the full-GB2312 fonts listed in gen_fonts.sh FULL_CJK_FONTS.
"""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
page_src = (ROOT / "ui/pages/ui_page12_xiaozhi_ai.c").read_text(encoding="utf-8")
gen_src = (ROOT / "tools/gen_fonts.sh").read_text(encoding="utf-8")

CHAT_FONT = "font_ui_16_500"

if f"const lv_font_t *font = &{CHAT_FONT};" not in page_src:
    print(f"FAIL: XiaoZhi chat message body must use {CHAT_FONT}", file=sys.stderr)
    sys.exit(1)

m = re.search(r'FULL_CJK_FONTS="([^"]*)"', gen_src)
if not m or CHAT_FONT not in m.group(1).split():
    print(f"FAIL: {CHAT_FONT} must be in gen_fonts.sh FULL_CJK_FONTS "
          "(chat text is dynamic, needs the full GB2312 set)", file=sys.stderr)
    sys.exit(1)

print("PASS: XiaoZhi chat font source check")
