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
        "icon_menu_claude","icon_menu_codex","icon_codex_logo","icon_menu_antigravity","icon_antigravity_logo","icon_menu_settings","icon_menu_host","icon_settings_wifi",
        "icon_settings_sun","icon_settings_info","icon_settings_network",
        "icon_settings_service",
        "icon_wx_sunny","icon_wx_partly","icon_wx_cloudy","icon_wx_rain",
        "icon_wx_thunder","icon_wx_snow",
        # 电池电量状态切图（battery.pen 页面11 导出，6 档 x 充电/非充电）
        "bat_0","bat_10","bat_25","bat_50","bat_75","bat_100",
        "bat_0_chg","bat_10_chg","bat_25_chg","bat_50_chg","bat_75_chg","bat_100_chg",
        # 小智 AI 页面资源（页面结构由小智ai.pen 中的真实节点还原）
        "xiaozhi_bg_decor","xiaozhi_mic_voice","xiaozhi_user_avatar","xiaozhi_robot_avatar"]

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
