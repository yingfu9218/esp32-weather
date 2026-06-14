#!/usr/bin/env python3
"""Static regression checks for the LVGL web admin access address hint."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
html = (ROOT / "src/web/bg.html").read_text()
httpd = (ROOT / "src/app_httpd.c").read_text()
page = (ROOT / "ui/pages/ui_page11_service.c").read_text()
glyphs = (ROOT / "tools/glyphs.py").read_text()
wifi_c = (ROOT / "src/app_wifi.c").read_text()
wifi_h = (ROOT / "src/app_wifi.h").read_text()

checks = {
    "H5 admin page has no address hint": "accessAddressHint" not in html
    and "访问地址：http://ip:8080" not in html
    and "webIp" not in html,
    "config API does not expose webIp for H5": "webIp" not in httpd
    and "app_wifi_get_ip(web_ip, sizeof(web_ip))" not in httpd,
    "LVGL page has access address hint below save": "访问地址：http://ip:8080" in page
    and "l_address" in page,
    "LVGL hint uses current WiFi IP when connected": "#include \"app_wifi.h\"" in page
    and "app_wifi_get_ip(ip, sizeof(ip))" in page
    and "访问地址：http://%s:8080" in page,
    "font subset includes new hint glyphs": "访问地址" in glyphs,
    "WiFi module exposes IP getter": "bool app_wifi_get_ip(char *buf, size_t buf_size);" in wifi_h
    and "bool app_wifi_get_ip(char *buf, size_t buf_size)" in wifi_c,
}

failed = [name for name, ok in checks.items() if not ok]
if failed:
    print("Web admin address hint checks failed:")
    for name in failed:
        print(f"- {name}")
    raise SystemExit(1)

print("Web admin address hint checks passed.")
