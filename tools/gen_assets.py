#!/usr/bin/env python3
"""PNG -> LVGL C 数组 (RGB565A8)，输出到 ui/assets/。变量名 = 文件名 stem。"""
import os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT  = os.path.join(ROOT, "ui", "assets")
LVGLIMG = os.path.join(ROOT, "third_party", "lvgl", "scripts", "LVGLImage.py")

BG   = ["background.png", "assets/static_page_1.png", "assets/static_page_2.png",
        "assets/static_page_4.png", "assets/static_page_5.png",
        "assets/static_page_9.png", "assets/static_page_10.png"]
ICON = ["icon_back","icon_refresh","icon_location","icon_drop","icon_calendar",
        "icon_clock_blue","icon_eye_off","icon_lock","icon_signal","icon_sun_high",
        "icon_sun_low","icon_claude_logo","icon_wifi_top","icon_wifi_big",
        "icon_wifi_small","icon_wifi_connected","icon_menu_clock","icon_menu_forecast",
        "icon_menu_claude","icon_menu_settings","icon_menu_host","icon_settings_wifi",
        "icon_settings_sun","icon_settings_info","icon_settings_network",
        "icon_settings_service",
        "icon_wx_sunny","icon_wx_partly","icon_wx_cloudy","icon_wx_rain",
        "icon_wx_thunder","icon_wx_snow"]

def main():
    os.makedirs(OUT, exist_ok=True)
    if not os.path.exists(LVGLIMG):
        sys.exit("LVGLImage.py 未找到: " + LVGLIMG)
    paths = [os.path.join(ROOT, p) for p in BG] + \
            [os.path.join(ROOT, "assets", n + ".png") for n in ICON]
    missing = [p for p in paths if not os.path.exists(p)]
    if missing:
        sys.exit("缺失源 PNG:\n" + "\n".join(missing))
    for p in paths:
        subprocess.run([sys.executable, LVGLIMG, "--ofmt", "C",
                        "--cf", "RGB565A8", "-o", OUT, p], check=True)
    print("生成 %d 个图片 C 文件 -> %s" % (len(paths), OUT))

if __name__ == "__main__":
    main()
