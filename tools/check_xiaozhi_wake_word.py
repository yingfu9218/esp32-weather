#!/usr/bin/env python3
"""Source checks for XiaoZhi local wake-word integration."""

from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]


def read(path):
    return (ROOT / path).read_text(encoding="utf-8")


def require(ok, message):
    if not ok:
        print(f"FAIL: {message}", file=sys.stderr)
        raise SystemExit(1)


src_cmake = read("src/CMakeLists.txt")
partitions = read("partitions.csv")
sdkconfig = read("sdkconfig.esp32-s3-devkitm-1")
app_h = read("src/app_xiaozhi.h")
platformio = read("platformio.ini")
sr_script = read("tools/platformio_srmodels.py")

wake_c = ROOT / "src/app_xiaozhi_wake.c"
wake_h = ROOT / "src/app_xiaozhi_wake.h"
require(wake_c.exists(), "app_xiaozhi_wake.c is missing")
require(wake_h.exists(), "app_xiaozhi_wake.h is missing")

wake_src = wake_c.read_text(encoding="utf-8")
app_src = read("src/app_xiaozhi.c")
main_src = read("src/main.c")

require("app_xiaozhi_wake.c" in src_cmake, "wake source is not built")
require("esp-sr" in src_cmake, "src component does not require esp-sr")
require("post:tools/platformio_srmodels.py" in platformio,
        "PlatformIO does not run ESP-SR model script after uploader setup")
require("UPLOADERFLAGS" in sr_script and "srmodels.bin" in sr_script,
        "PlatformIO upload does not flash ESP-SR model artifacts")
require("model," in partitions, "model partition is missing")
require("CONFIG_SR_WN_WN9_NIHAOXIAOZHI_TTS=y" in sdkconfig, "你好小智 WakeNet model is not selected")
require("CONFIG_MODEL_IN_FLASH=y" in sdkconfig, "WakeNet model is not configured for flash loading")
require("app_xiaozhi_wake_init" in main_src, "wake task is not initialized")
require(main_src.index("app_xiaozhi_wake_init") > main_src.index("app_xiaozhi_init"),
        "wake task should start after XiaoZhi initialization")
require(main_src.index("app_xiaozhi_wake_init") > main_src.index("app_host_monitor_init"),
        "wake task should start after core app tasks to avoid early internal RAM pressure")
require("xTaskCreateStaticPinnedToCore(wake_task" in wake_src,
        "wake task must use a static internal-RAM stack")
require("DRAM_ATTR" in wake_src and "s_wake_stack" in wake_src,
        "wake task stack must be statically reserved in internal DRAM")
require("xTaskCreatePinnedToCoreWithCaps(wake_task" not in wake_src,
        "wake task must not use a PSRAM stack; esp_srmodel_init mmap can assert")
require("esp_srmodel_init(\"model\")" in wake_src, "wake task does not load model partition")
require("esp_wn_handle_from_name" in wake_src, "wake task does not use WakeNet")
require("wake_runtime_release" in wake_src and "->destroy" in wake_src,
        "wake runtime must be released when XiaoZhi is busy to preserve internal RAM")
require("wake_runtime_init" in wake_src and "app_xiaozhi_wake_is_allowed" in wake_src,
        "WakeNet should load only when XiaoZhi is ready to listen")
require("->clean" not in wake_src,
        "WakeNet clean can dereference null internal queues on low-memory create")
require("nihaoxiaozhi" in wake_src, "wake task does not select the 你好小智 model")
require("app_xiaozhi_wake_trigger" in app_h, "wake trigger API is missing")
require("app_xiaozhi_wake_trigger" in app_src, "wake trigger implementation is missing")
require("ui_nav_to_async(12)" in app_src, "wake trigger does not navigate to XiaoZhi page")
require("s_auto_release" in app_src, "auto-release recording mode is missing")
require("xTaskCreatePinnedToCoreWithCaps(xiaozhi_task" in app_src and "MALLOC_CAP_SPIRAM" in app_src,
        "XiaoZhi background task should use a PSRAM stack to leave internal RAM for websocket/WakeNet")
require("config_snapshot_copy(&cfg)" in app_src,
        "XiaoZhi background task should use a RAM config snapshot instead of reading NVS")

print("PASS: xiaozhi wake-word source checks")
