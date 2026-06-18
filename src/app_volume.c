#include "app_volume.h"

#include "app_config.h"
#include "bsp_audio.h"
#include "esp_log.h"
#include "ui/ui.h"
#include "ui/ui_data.h"

static const char *TAG = "app_volume";
static int s_level = 100;

static void sync_ui(void *user_data)
{
    (void)user_data;
    volume_t d = {s_level};
    ui_volume_update(&d);
}

static void on_ui_change(int level, int commit)
{
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    s_level = level;
    bsp_audio_set_volume(level);
    if (commit) {
        esp_err_t err = app_config_save_volume(level);
        if (err != ESP_OK) ESP_LOGW(TAG, "persist failed: %s", esp_err_to_name(err));
    }
}

esp_err_t app_volume_init(void)
{
    app_config_load_volume(&s_level);
    if (s_level < 0) s_level = 0;
    if (s_level > 100) s_level = 100;
    bsp_audio_set_volume(s_level);
    ui_register_volume_cb(on_ui_change);
    lv_async_call(sync_ui, NULL);
    ESP_LOGI(TAG, "volume init: level=%d", s_level);
    return ESP_OK;
}
