#!/usr/bin/env python3
"""Static regression checks for saved WiFi reconnect behavior."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
wifi = (ROOT / "src/app_wifi.c").read_text()

checks = {
    "disconnect reason is logged": "STA disconnected: reason=%u" in wifi,
    "saved reconnect task exists": "reconnect_task" in wifi
    and "APP_WIFI_RECONNECT_PERIOD_MS" in wifi,
    "disconnect schedules saved reconnect": "schedule_saved_reconnect()" in wifi,
    "periodic reconnect reloads saved credentials": "load_credentials(ssid, sizeof(ssid), password, sizeof(password))" in wifi
    and "start_connect(ssid, password, false, false)" in wifi,
    "got ip cancels reconnect loop": "s_reconnect_pending = false" in wifi
    and "xTaskNotifyGive(s_reconnect_task)" in wifi,
}

failed = [name for name, ok in checks.items() if not ok]
if failed:
    print("WiFi reconnect checks failed:")
    for name in failed:
        print(f"- {name}")
    raise SystemExit(1)

print("WiFi reconnect checks passed.")
