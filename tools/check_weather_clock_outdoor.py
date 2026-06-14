#!/usr/bin/env python3
"""Static regression checks for page 2 outdoor weather temperature."""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
page = (ROOT / "ui/pages/ui_page2_clock.c").read_text()
data = (ROOT / "ui/ui_data.h").read_text()
weather = (ROOT / "src/app_weather.c").read_text()
glyphs = (ROOT / "tools/glyphs.py").read_text()

sensor_match = re.search(
    r"void\s+ui_clock_sensor_update\s*\([^)]*\)\s*\{(?P<body>.*?)\n\}",
    page,
    re.S,
)
sensor_body = sensor_match.group("body") if sensor_match else ""

weather_update_takes_temperature = re.search(
    r"void\s+ui_clock_weather_update\s*\([^;)]*const char \*weather_text[^;)]*weather_icon_t icon[^;)]*int outdoor_temperature",
    data,
    re.S,
) and re.search(
    r"void\s+ui_clock_weather_update\s*\([^)]*int outdoor_temperature[^)]*\)\s*\{",
    page,
    re.S,
)

checks = {
    "clock weather API accepts outdoor temperature": bool(weather_update_takes_temperature),
    "outdoor label uses weather temperature": '"室外 %d°C"' in page and "outdoor_temperature" in page,
    "sensor update leaves outdoor temperature alone": "lv_label_set_text(l_feel" not in sensor_body,
    "current weather parser reads now.temp": 'jstr(now, "temp")' in weather,
    "weather refresh pushes now.temp to clock": "int outdoor_temperature = atoi(jstr(now, \"temp\"));" in weather
    and re.search(
        r"push_now\s*\([^;]*outdoor_temperature\s*\)",
        weather,
        re.S,
    )
    is not None,
    "font glyph subset includes outdoor label": "室外" in glyphs,
}

failed = [name for name, ok in checks.items() if not ok]
if failed:
    print("Weather clock outdoor temperature checks failed:")
    for name in failed:
        print(f"- {name}")
    raise SystemExit(1)

print("Weather clock outdoor temperature checks passed.")
