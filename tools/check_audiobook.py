#!/usr/bin/env python3
"""Static regression checks for SD-card audiobook pages and playback wiring."""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


def require(condition, message):
    if not condition:
        print(f"FAIL: {message}", file=sys.stderr)
        raise SystemExit(1)


menu = read("ui/pages/ui_page1_menu.c")
ui = read("ui/ui.c")
app = read("src/app_audiobook.cpp")
cmake = read("src/CMakeLists.txt")
config = read("sdkconfig.esp32-s3-devkitm-1")

for page_file in (
    "ui/pages/ui_page15_audiobook_list.c",
    "ui/pages/ui_page16_audiobook_detail.c",
    "ui/pages/ui_page17_audiobook_player.c",
):
    require((ROOT / page_file).exists(), f"{page_file} is missing")

require("有声书" in menu and "(intptr_t)15" in menu,
        "menu audiobook entry is missing")
require("ui_page15_audiobook_list_create" in ui,
        "audiobook list page is not registered")
require("ui_page16_audiobook_detail_create" in ui,
        "audiobook detail page is not registered")
require("ui_page17_audiobook_player_create" in ui,
        "audiobook player page is not registered")
require('const char *expected = SD_MOUNT_POINT "/books"' in app and
        "discover_books_root" in app,
        "the SD root books directory discovery is missing")
require("book_directory = opendir(directory)" in app and
        "regular_file(info_path)" not in app,
        "UTF-8 book directories still depend on FatFs stat prechecks")
require("find_top_json_value" in app and "summary_chapter_count" in app,
        "book list still builds a full chapter JSON tree")
require('strcasecmp(extension, ".aac")' in app and "esp_aac_dec_open" in app and
        "esp_aac_dec_decode" in app,
        "AAC/ADTS decoder selection is missing")
require("next_adts_frame" in app and "adts_frame_length" in app,
        "AAC playback does not preserve ADTS frame boundaries")
require('ESP_LOGI(TAG, "SD root entry:' in app and
        'ESP_LOGI(TAG, "scanning %s"' in app,
        "the books root scan diagnostics are missing")
require("GPIO_NUM_48" in app and "GPIO_NUM_47" in app and "GPIO_NUM_2" in app,
        "SDMMC pins do not match schematic v2")
require('"bookinfo.json"' in app and '"chapters"' in app and
        '"audio_file"' in app and '"cover_file"' in app,
        "bookinfo fields are not parsed")
require("chapter_revision" in app and "JSON parse failed" in app,
        "chapter loading errors are not observable")
require("micro_mp3::Mp3Decoder" in app and "bsp_audio_spk_write" in app,
        "MP3 decode to I2S playback is not wired")
require("AUDIOBOOK_IO_CHUNK (32 * 1024)" in app and
        "fast_audio_buffer_alloc" in app and "audiobook_ui_task" in app,
        "audiobook streaming buffers/tasks are not optimized")
require('audiobook_task, "audiobook", 20480, NULL, 6, NULL, 1' in app,
        "decoder task is not pinned to the real-time core/priority")
detail = read("ui/pages/ui_page16_audiobook_detail.c")
require("CHAPTER_ROW_POOL" in detail and "update_visible_rows" in detail,
        "large chapter lists are not virtualized")
require("s_chapter_source" in detail and "lv_malloc" not in detail,
        "detail page still duplicates the complete chapter array")
require('"app_audiobook.cpp"' in cmake, "audiobook service is not built")
require("CONFIG_FATFS_LFN_HEAP=y" in config and
        "CONFIG_FATFS_API_ENCODING_UTF_8=y" in config,
        "UTF-8 long filename support is not enabled")
require("CONFIG_MP3_DECODER_PREFER_INTERNAL=y" in config and
        "CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240=y" in config,
        "MP3 performance memory/clock configuration is missing")

audio = read("src/bsp_audio.c")
require("txc.dma_desc_num = 8" in audio and "txc.dma_frame_num = 512" in audio,
        "speaker DMA jitter buffer is too small")
require("SPK_SCALE_BUFFER_SAMPLES 2880" in audio,
        "speaker volume scaling still fragments I2S writes")

print("PASS: audiobook source checks")
