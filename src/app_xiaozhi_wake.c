#include "app_xiaozhi_wake.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "app_xiaozhi.h"
#include "bsp_audio.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_wn_iface.h"
#include "esp_wn_models.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "model_path.h"

static const char *TAG = "xiaozhi_wake";
#define WAKE_TASK_STACK_BYTES 4096

static TaskHandle_t s_wake_task;
static StaticTask_t s_wake_tcb;
static DRAM_ATTR __attribute__((aligned(16))) StackType_t s_wake_stack[WAKE_TASK_STACK_BYTES];
static bool s_initialized;

typedef struct {
    const esp_wn_iface_t *wn;
    model_iface_data_t *data;
    int16_t *pcm;
    int chunk;
    bool mic_on;
} wake_runtime_t;

static void log_heap(const char *where)
{
    ESP_LOGI(TAG, "%s heap internal=%u largest_internal=%u free8=%u largest8=%u",
             where,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

static void wake_runtime_release(wake_runtime_t *rt)
{
    if (rt->mic_on) {
        bsp_audio_mic_stop();
        rt->mic_on = false;
    }
    if (rt->wn && rt->data) {
        rt->wn->destroy(rt->data);
    }
    free(rt->pcm);
    rt->wn = NULL;
    rt->data = NULL;
    rt->pcm = NULL;
    rt->chunk = 0;
    log_heap("wake runtime released");
}

static bool wake_runtime_init(wake_runtime_t *rt)
{
    if (rt->data && rt->pcm) return true;

    srmodel_list_t *models = esp_srmodel_init("model");
    if (!models) {
        ESP_LOGE(TAG, "load sr model partition failed");
        return false;
    }

    char *model_name = esp_srmodel_filter(models, ESP_WN_PREFIX, "nihaoxiaozhi");
    if (!model_name) {
        ESP_LOGE(TAG, "nihaoxiaozhi WakeNet model not found");
        return false;
    }

    const esp_wn_iface_t *wn = esp_wn_handle_from_name(model_name);
    if (!wn) {
        ESP_LOGE(TAG, "WakeNet handle not found for %s", model_name);
        return false;
    }

    /* 单麦克风近场唤醒优先保证召回率。DET_MODE_95 是 WakeNet 官方提供的
     * 高灵敏度模式；DET_MODE_90 在真机上即使收到清晰、满速的 16 kHz 音频，
     * 仍经常漏掉“你好小智”。代价是误唤醒概率略升。*/
    model_iface_data_t *wn_data = wn->create(model_name, DET_MODE_95);
    if (!wn_data) {
        ESP_LOGE(TAG, "WakeNet create failed for %s", model_name);
        return false;
    }

    float default_threshold = wn->get_det_threshold(wn_data, 1);
    int threshold_set = wn->set_det_threshold(wn_data, 0.50f, 1);
    ESP_LOGI(TAG, "wake threshold %.3f -> %.3f (set=%d)", default_threshold,
             wn->get_det_threshold(wn_data, 1), threshold_set);

    int chunk = wn->get_samp_chunksize(wn_data);
    int rate = wn->get_samp_rate(wn_data);
    ESP_LOGI(TAG, "wake model=%s word=%s chunk=%d rate=%d",
             model_name, esp_wn_wakeword_from_name(model_name), chunk, rate);
    if (rate != BSP_MIC_SAMPLE_RATE) {
        ESP_LOGW(TAG, "wake model rate %d differs from mic rate %d", rate, BSP_MIC_SAMPLE_RATE);
    }

    int16_t *pcm = heap_caps_malloc(chunk * sizeof(int16_t),
                                    MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!pcm) pcm = malloc(chunk * sizeof(int16_t));
    if (!pcm) {
        ESP_LOGE(TAG, "wake pcm alloc failed");
        wn->destroy(wn_data);
        return false;
    }

    rt->wn = wn;
    rt->data = wn_data;
    rt->pcm = pcm;
    rt->chunk = chunk;
    rt->mic_on = false;
    log_heap("wake runtime ready");
    ESP_LOGI(TAG, "wake task stack high-water=%u",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    return true;
}

static void wake_task(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "wake task started");
    wake_runtime_t rt = {0};
    uint32_t frames = 0;
    int peak = 0;
    TickType_t last_log = xTaskGetTickCount();
    TickType_t last_wait_log = 0;
    while (1) {
        if (!app_xiaozhi_wake_is_allowed()) {
            TickType_t now = xTaskGetTickCount();
            if (now - last_wait_log >= pdMS_TO_TICKS(5000)) {
                bool initialized = false;
                bool ws_ready = false;
                bool activating = false;
                bool recording = false;
                bool tts_playing = false;
                xiaozhi_state_t state = XIAOZHI_STATE_IDLE;
                app_xiaozhi_wake_status_snapshot(&initialized, &ws_ready, &activating,
                                                 &recording, &tts_playing, &state);
                ESP_LOGI(TAG, "wake waiting init=%d ws=%d activating=%d recording=%d tts=%d state=%d",
                         initialized ? 1 : 0, ws_ready ? 1 : 0, activating ? 1 : 0,
                         recording ? 1 : 0, tts_playing ? 1 : 0, (int)state);
                last_wait_log = now;
            }
            if (rt.mic_on) {
                ESP_LOGI(TAG, "wake listening paused frames=%u peak=%d",
                         (unsigned)frames, peak);
            }
            if (rt.data || rt.pcm) wake_runtime_release(&rt);
            frames = 0;
            peak = 0;
            last_log = xTaskGetTickCount();
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        if (!wake_runtime_init(&rt)) {
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }

        if (!rt.mic_on) {
            esp_err_t err = bsp_audio_mic_start();
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "wake mic start failed: %s", esp_err_to_name(err));
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
            rt.mic_on = true;
            frames = 0;
            peak = 0;
            last_log = xTaskGetTickCount();
            ESP_LOGI(TAG, "wake listening for 你好小智");
        }

        int n = bsp_audio_mic_read(rt.pcm, rt.chunk, 100);
        if (n < rt.chunk) continue;
        frames++;
        for (int i = 0; i < n; i++) {
            int v = abs((int)rt.pcm[i]);
            if (v > peak) peak = v;
        }
        TickType_t now = xTaskGetTickCount();
        if (now - last_log >= pdMS_TO_TICKS(5000)) {
            int channel = 0;
            int preclip_peak = 0;
            uint32_t wraps = 0;
            bsp_audio_mic_signal_snapshot(&channel, &preclip_peak, &wraps);
            ESP_LOGI(TAG, "wake listening frames=%u peak=%d ch=%d preclip=%d wraps=%u",
                     (unsigned)frames, peak, channel, preclip_peak, (unsigned)wraps);
            peak = 0;
            last_log = now;
        }

        wakenet_state_t detected = rt.wn->detect(rt.data, rt.pcm);
        if (detected == WAKENET_DETECTED) {
            ESP_LOGI(TAG, "wake word detected");
            wake_runtime_release(&rt);
            app_xiaozhi_wake_trigger();
            vTaskDelay(pdMS_TO_TICKS(700));
        }
    }
}

esp_err_t app_xiaozhi_wake_init(void)
{
    if (s_initialized) return ESP_OK;

    s_wake_task = xTaskCreateStaticPinnedToCore(wake_task, "xz_wake",
                                                WAKE_TASK_STACK_BYTES, NULL, 4,
                                                s_wake_stack, &s_wake_tcb,
                                                tskNO_AFFINITY);
    if (!s_wake_task) {
        ESP_LOGE(TAG, "wake task create failed");
        return ESP_ERR_NO_MEM;
    }
    s_initialized = true;
    log_heap("wake task ready");
    return ESP_OK;
}
