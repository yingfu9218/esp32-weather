#include "app_xiaozhi.h"

#include <stdlib.h>
#include <string.h>
#include "app_brightness.h"
#include "app_config.h"
#include "app_powersave.h"
#include "app_wifi.h"
#include "app_opus.h"
#include "app_time.h"
#include "bsp_audio.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl_port.h"
#include "ui.h"
#include "ui_data.h"

static const char *TAG = "app_xiaozhi";

static char s_ota_url[128];
static char s_ws_url[160];
static char s_ws_token[96];
static char s_mac[18];
static char s_client_id[40];
static bool s_activating;
static esp_websocket_client_handle_t s_ws;
static int s_spk_rate = 24000;
static volatile bool s_ws_ready;
static volatile bool s_ws_suspended;   /* 节能息屏：断开 ws 省 RF（见 app_xiaozhi_set_suspended） */
static TaskHandle_t s_mic_task;
static TaskHandle_t s_tts_task;
static TaskHandle_t s_xiaozhi_task;
static SemaphoreHandle_t s_cfg_lock;
static app_config_t s_cfg;
static QueueHandle_t s_tts_q;
typedef struct { uint8_t *data; int len; } tts_pkt_t;
static volatile bool s_recording;
static volatile bool s_auto_release;
static volatile bool s_tts_playing;
static volatile bool s_initialized;
static volatile bool s_talk_held;     /* 说话键是否按住（按下=true，松开=false）*/
static volatile bool s_press_pending; /* 按下时 ws 未就绪：待连接就绪后自动开始录音 */
static volatile bool s_abort_pending; /* 播放中按下(barge-in)：由 mic_task 发 abort。
                                       * 不能在 start_recording 里直接发——它可能运行在
                                       * LVGL 任务(触屏按下)，持 LVGL 锁再等 ws 锁，而
                                       * ws 任务持 ws 锁分发消息时又在等 LVGL 锁，会 ABBA 死锁 */

static xiaozhi_state_t s_state = XIAOZHI_STATE_IDLE;
static volatile uint32_t s_thinking_since_ms;  /* 进 THINKING 的时间戳，用于超时自愈 */
static volatile bool s_mic_running;            /* mic_task 是否真的在录音会话中：区分“真在录”与“s_recording 悬挂为真” */
static volatile uint32_t s_mic_heartbeat_ms;   /* mic_task 录音循环心跳，供看门狗判定卡死 */
static uint32_t s_ws_text_events;
static uint32_t s_ui_message_updates;

typedef struct {
    xiaozhi_message_role_t role;
    char text[XIAOZHI_MESSAGE_TEXT_MAX];
    char time[XIAOZHI_MESSAGE_TIME_MAX];
} xiaozhi_ui_message_t;

static void start_recording(bool auto_release);

static void log_heap(const char *label)
{
    ESP_LOGI(TAG, "%s heap free8=%u largest8=%u internal=%u largest_internal=%u psram=%u",
             label,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}

static void set_ui_state(xiaozhi_state_t st)
{
    s_state = st;
    lvgl_port_lock();
    ui_xiaozhi_set_state(st);
    lvgl_port_unlock();
}

static void show_activation(const char *code)
{
    lvgl_port_lock();
    ui_xiaozhi_show_activation(code);
    lvgl_port_unlock();
}

static void config_snapshot_refresh(void)
{
    app_config_t cfg;
    if (app_config_load(&cfg) != ESP_OK) {
        ESP_LOGW(TAG, "load xiaozhi config failed");
        memset(&cfg, 0, sizeof(cfg));
    }

    if (s_cfg_lock) xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    s_cfg = cfg;
    if (s_cfg_lock) xSemaphoreGive(s_cfg_lock);
}

static void config_snapshot_copy(app_config_t *out)
{
    if (!out) return;
    if (s_cfg_lock) xSemaphoreTake(s_cfg_lock, portMAX_DELAY);
    *out = s_cfg;
    if (s_cfg_lock) xSemaphoreGive(s_cfg_lock);
}

static void on_config_changed(void)
{
    config_snapshot_refresh();
    /* 服务器配置可能已变：清掉缓存的 ws 端点，强制下次走完整 OTA 重新取址，
     * 并立刻唤醒重连任务让新配置即时生效。*/
    s_ws_url[0] = '\0';
    if (s_xiaozhi_task) xTaskNotifyGive(s_xiaozhi_task);
}

/* POST {ota_url}，解析 websocket.url/token 与 activation.code。
 * 返回 ESP_OK 且 s_activating=false 表示已激活、s_ws_url 可用。 */
static esp_err_t ota_check(void)
{
    char body[256];
    snprintf(body, sizeof(body),
        "{\"mac_address\":\"%s\",\"uuid\":\"%s\","
        "\"application\":{\"name\":\"esp32-weather\",\"version\":\"1.0.0\"},"
        "\"board\":{\"type\":\"esp32-weather\"}}", s_mac, s_client_id);

    char resp[1024]; int rlen = 0;
    esp_http_client_config_t cfg = { .url = s_ota_url, .method = HTTP_METHOD_POST,
                                     .timeout_ms = 8000 };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_http_client_set_header(c, "Device-Id", s_mac);
    esp_http_client_set_header(c, "Client-Id", s_client_id);
    esp_err_t err = esp_http_client_open(c, strlen(body));
    if (err == ESP_OK && esp_http_client_write(c, body, strlen(body)) >= 0) {
        esp_http_client_fetch_headers(c);
        rlen = esp_http_client_read_response(c, resp, sizeof(resp) - 1);
    } else err = ESP_FAIL;
    esp_http_client_cleanup(c);
    if (err != ESP_OK || rlen <= 0) { ESP_LOGW(TAG, "OTA POST failed"); return ESP_FAIL; }
    resp[rlen] = '\0';
    ESP_LOGI(TAG, "OTA resp: %s", resp);

    cJSON *root = cJSON_Parse(resp);
    if (!root) return ESP_FAIL;
    cJSON *ws = cJSON_GetObjectItem(root, "websocket");
    if (ws) {
        cJSON *u = cJSON_GetObjectItem(ws, "url");
        cJSON *t = cJSON_GetObjectItem(ws, "token");
        if (cJSON_IsString(u)) lv_strlcpy(s_ws_url, u->valuestring, sizeof(s_ws_url));
        if (cJSON_IsString(t)) lv_strlcpy(s_ws_token, t->valuestring, sizeof(s_ws_token));
    }
    cJSON *act = cJSON_GetObjectItem(root, "activation");
    if (act) {
        cJSON *code = cJSON_GetObjectItem(act, "code");
        if (cJSON_IsString(code)) { s_activating = true; show_activation(code->valuestring); }
    } else {
        s_activating = false;
    }
    cJSON_Delete(root);
    return s_ws_url[0] ? ESP_OK : ESP_FAIL;
}

static void ui_message_async_cb(void *arg)
{
    xiaozhi_ui_message_t *message = arg;
    if (!message) return;

    ui_xiaozhi_append_message(message->role, message->text, message->time);
    heap_caps_free(message);

    s_ui_message_updates++;
    if (s_ui_message_updates == 1 || (s_ui_message_updates % 8) == 0) {
        /* LVGL 现在跑在自己的独占堆上（ui/lv_port_mem.c 的 UI_POOL_BYTES，池从
         * PSRAM 取一整块后用 multi_heap 自建堆），所以这几个数是这块池的水位，
         * 不是整个 PSRAM 堆的：used 逼近 100%% 说明 UI_POOL_BYTES 给小了（届时
         * 串口还会出现 "pool exhausted"），frag 一路走高说明还有分配模式在制造
         * 碎片。改本次优化之前 lv_mem_monitor_core 是空实现，这几个数恒为 0。*/
        lv_mem_monitor_t mon = {0};
        lv_mem_monitor(&mon);
        ESP_LOGI(TAG,
                 "chat ui updates=%u messages_max=%d lvgl_pool_free=%u largest=%u "
                 "used=%u%% frag=%u%% lvgl_stack_hwm=%u",
                 (unsigned)s_ui_message_updates, XIAOZHI_MESSAGE_MAX,
                 (unsigned)mon.free_size, (unsigned)mon.free_biggest_size,
                 (unsigned)mon.used_pct, (unsigned)mon.frag_pct,
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
    }
}

/* WebSocket 回调栈只有 4KB，只复制消息并投递；气泡创建/删除统一在 LVGL
 * 任务执行，避免长对话时在网络任务里做全量 UI 重绘。 */
static bool ui_append_async(xiaozhi_message_role_t role, const char *text)
{
    xiaozhi_ui_message_t *message = heap_caps_calloc(
        1, sizeof(*message), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!message) {
        ESP_LOGE(TAG, "chat ui event alloc failed len=%u", (unsigned)strlen(text ? text : ""));
        log_heap("chat ui event alloc failed");
        return false;
    }

    message->role = role;
    lv_strlcpy(message->text, text ? text : "", sizeof(message->text));
    app_time_now_hhmm(message->time, sizeof(message->time));

    lvgl_port_lock();
    lv_result_t result = lv_async_call(ui_message_async_cb, message);
    lvgl_port_unlock();
    if (result != LV_RESULT_OK) {
        heap_caps_free(message);
        ESP_LOGE(TAG, "schedule chat ui update failed");
        return false;
    }
    return true;
}

static const char *json_str(const cJSON *obj, const char *key)
{
    const cJSON *v = cJSON_GetObjectItem(obj, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}

static void handle_text_json(const char *data, int len)
{
    cJSON *root = cJSON_ParseWithLength(data, len);
    if (!root) return;
    const cJSON *type = cJSON_GetObjectItem(root, "type");
    if (cJSON_IsString(type)) {
        s_ws_text_events++;
        ESP_LOGI(TAG, "rx text type=%s state=%s len=%d", type->valuestring, json_str(root, "state"), len);
        if (s_ws_text_events == 1 || (s_ws_text_events % 16) == 0) {
            ESP_LOGI(TAG, "ws text events=%u stack_hwm=%u",
                     (unsigned)s_ws_text_events,
                     (unsigned)uxTaskGetStackHighWaterMark(NULL));
            log_heap("websocket text diagnostics");
        }
        if (strcmp(type->valuestring, "hello") == 0) {
            const cJSON *ap = cJSON_GetObjectItem(root, "audio_params");
            const cJSON *sr = ap ? cJSON_GetObjectItem(ap, "sample_rate") : NULL;
            if (cJSON_IsNumber(sr)) s_spk_rate = sr->valueint;
            app_opus_decoder_reset(s_spk_rate);
            s_ws_ready = true;
            ESP_LOGI(TAG, "websocket hello received, ready (spk_rate=%d)", s_spk_rate);
            set_ui_state(XIAOZHI_STATE_IDLE);
            /* 若用户在连接就绪前就按住了说话键，连上后立刻开始录音，
             * 避免“第一次长按没反应、第二次才录”的问题。*/
            if (s_press_pending && s_talk_held && !s_recording) {
                s_press_pending = false;
                ESP_LOGI(TAG, "pending press -> start recording");
                start_recording(false);
            }
        } else if (strcmp(type->valuestring, "stt") == 0) {
            const cJSON *t = cJSON_GetObjectItem(root, "text");
            if (cJSON_IsString(t)) ui_append_async(XIAOZHI_MSG_USER, t->valuestring);
        } else if (strcmp(type->valuestring, "tts") == 0) {
            const cJSON *st = cJSON_GetObjectItem(root, "state");
            const cJSON *t = cJSON_GetObjectItem(root, "text");
            if (cJSON_IsString(st)) {
                if (strcmp(st->valuestring, "start") == 0) {
                    s_tts_playing = true;
                    bsp_audio_spk_start(s_spk_rate);
                    set_ui_state(XIAOZHI_STATE_SPEAKING);
                } else if (strcmp(st->valuestring, "sentence_start") == 0 && cJSON_IsString(t)) {
                    ui_append_async(XIAOZHI_MSG_ASSISTANT, t->valuestring);
                } else if (strcmp(st->valuestring, "stop") == 0) {
                    /* 把停止信号排入队列，确保 tts_task 播完所有帧后再关功放，避免末尾杂音。
                     * 队列 16 深、每帧 60ms，1s 内必能腾出槽位；若仍失败必须直接兜底关闭，
                     * 否则 s_tts_playing 永远为 true → 唤醒词从此失效。*/
                    tts_pkt_t stop = { .data = NULL, .len = -1 };
                    if (!s_tts_q || xQueueSend(s_tts_q, &stop, pdMS_TO_TICKS(1000)) != pdTRUE) {
                        ESP_LOGW(TAG, "tts stop enqueue failed, force stop");
                        bsp_audio_spk_stop();
                        s_tts_playing = false;
                    }
                    /* 不要覆盖正在进行的录音：打断播放(barge-in)时用户已按下开始新一轮，
                     * 此处若无条件设 IDLE 会把刚点亮的“聆听中”动画盖回“按住说话”，
                     * 造成“在录音却显示待机”的错觉。仅在没有录音时才回 IDLE。*/
                    if (!s_recording) set_ui_state(XIAOZHI_STATE_IDLE);
                }
            }
        }
    }
    cJSON_Delete(root);
}

/* tts_task: 从队列取 Opus 帧 → decode → I2S 写扬声器。
 * 放 PSRAM 栈（16KB）让 opus_decode 不再挤占内部 RAM。*/
static void tts_task(void *arg)
{
    (void)arg;
    /* PCM 输出缓冲：60ms@48kHz = 2880 样本，放 PSRAM */
    int16_t *pcm = heap_caps_malloc(2880 * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!pcm) { ESP_LOGE(TAG, "tts pcm alloc fail"); vTaskDelete(NULL); return; }
    uint32_t frames = 0;
    tts_pkt_t pkt;
    for (;;) {
        if (xQueueReceive(s_tts_q, &pkt, portMAX_DELAY) != pdTRUE) continue;
        if (pkt.data == NULL) {
            /* STOP sentinel：所有音频帧已播完，现在才关功放 */
            bsp_audio_spk_stop();
            s_tts_playing = false;
            frames = 0;
            continue;
        }
        int n = app_opus_decode(pkt.data, pkt.len, pcm, 2880);
        heap_caps_free(pkt.data);
        if (n <= 0) { if (n < 0) ESP_LOGW(TAG, "tts decode err %d", n); continue; }
        frames++;
        if (frames == 1 || (frames % 20) == 0)
            ESP_LOGI(TAG, "tts frame=%u pcm=%d", (unsigned)frames, n);
        bsp_audio_spk_write(pcm, n);
    }
}

/* WS 回调只做轻量操作：把裸 Opus 帧复制到 PSRAM 后投入队列 */
static void handle_bin_opus(const uint8_t *data, int len)
{
    if (!s_tts_q || len <= 0) return;
    uint8_t *buf = heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) { ESP_LOGW(TAG, "tts alloc fail len=%d", len); return; }
    memcpy(buf, data, len);
    tts_pkt_t pkt = { .data = buf, .len = len };
    if (xQueueSend(s_tts_q, &pkt, 0) != pdTRUE) {
        ESP_LOGW(TAG, "tts queue full, drop");
        heap_caps_free(buf);
    }
}

static void ws_event_cb(void *arg, esp_event_base_t base, int32_t id, void *event_data)
{
    (void)arg;
    (void)base;
    esp_websocket_event_data_t *d = event_data;
    switch (id) {
        case WEBSOCKET_EVENT_CONNECTED: {
            ESP_LOGI(TAG, "websocket connected, send hello");
            const char *hello =
                "{\"type\":\"hello\",\"version\":1,\"transport\":\"websocket\","
                "\"audio_params\":{\"format\":\"opus\",\"sample_rate\":16000,"
                "\"channels\":1,\"frame_duration\":60}}";
            esp_websocket_client_send_text(s_ws, hello, strlen(hello), pdMS_TO_TICKS(5000));
            break;
        }
        case WEBSOCKET_EVENT_DATA:
            if (d->op_code == 0x01 && d->data_len > 0)        /* text */
                handle_text_json(d->data_ptr, d->data_len);
            else if (d->op_code == 0x02 && d->data_len > 0)   /* binary */
                handle_bin_opus((const uint8_t *)d->data_ptr, d->data_len);
            break;
        case WEBSOCKET_EVENT_DISCONNECTED:
        case WEBSOCKET_EVENT_CLOSED:
        case WEBSOCKET_EVENT_ERROR:
            s_ws_ready = false;
            /* 录音中断线：立即结束本轮录音。否则 mic_task 循环退不出（尤其唤醒词
             * 自动收音模式没人松键），而 xiaozhi_task 又因 s_recording 为 true 拒绝
             * 重连，形成"卡在正在录音动画"的死循环。*/
            s_recording = false;
            ESP_LOGW(TAG, "websocket disconnected");
            if (s_ota_url[0] != '\0' && !s_activating) set_ui_state(XIAOZHI_STATE_CONNECTING);
            /* 立刻唤醒重连任务，别等保活 sleep 到期，缩短“断线→可用”的不可用窗口，
             * 避免下一次长按落在空档里录不上。*/
            if (s_xiaozhi_task) xTaskNotifyGive(s_xiaozhi_task);
            break;
        default: break;
    }
}

static esp_err_t ws_connect(void)
{
    s_ws_ready = false;
    if (s_ws) { esp_websocket_client_destroy(s_ws); s_ws = NULL; }
    char headers[256];
    snprintf(headers, sizeof(headers),
        "Authorization: Bearer %s\r\nProtocol-Version: 1\r\n"
        "Device-Id: %s\r\nClient-Id: %s\r\n",
        s_ws_token[0] ? s_ws_token : "test-token", s_mac, s_client_id);
    esp_websocket_client_config_t cfg = {
        .uri = s_ws_url,
        .headers = headers,
        .task_name = "xz_ws",
        /* WS 协议 + 小 JSON 解析（opus_decode 在 tts_task）；收到消息后会调
         * set_ui_state→LVGL，栈不能太小。内部 RAM 已通过缩小 LCD 绘制缓冲腾出，
         * 给足 4096 余量（2560 会在 hello 后处理消息时栈溢出重启）。*/
        .task_stack = 4096,
        .task_prio = 5,
        .disable_auto_reconnect = true,
        .reconnect_timeout_ms = 3000,
        .network_timeout_ms = 8000,
        .ping_interval_sec = 5,     /* 主动心跳：服务器静默断开(半断)时 s_ws_ready 仍 true，靠 ping 及时检测，避免卡 THINKING 直到 TCP 超时 */
        .buffer_size = 1024,
    };
    ESP_LOGI(TAG, "websocket start uri=%s token_len=%u", s_ws_url, (unsigned)strlen(s_ws_token));
    log_heap("before websocket init");
    s_ws = esp_websocket_client_init(&cfg);
    if (!s_ws) {
        log_heap("websocket init failed");
        return ESP_FAIL;
    }
    esp_websocket_register_events(s_ws, WEBSOCKET_EVENT_ANY, ws_event_cb, NULL);
    esp_err_t err = esp_websocket_client_start(s_ws);
    if (err != ESP_OK) {
        log_heap("websocket start failed");
        esp_websocket_client_destroy(s_ws);
        s_ws = NULL;
    }
    return err;
}

static void send_listen(const char *state)
{
    if (!s_ws) return;
    char m[96];
    snprintf(m, sizeof(m), "{\"type\":\"listen\",\"state\":\"%s\",\"mode\":\"manual\"}", state);
    /* 有界超时：连接半断时 portMAX_DELAY 会把 mic_task 永久卡死在这里 */
    int sent = esp_websocket_client_send_text(s_ws, m, strlen(m), pdMS_TO_TICKS(2000));
    if (sent < 0) ESP_LOGW(TAG, "send listen %s failed", state);
    else ESP_LOGI(TAG, "tx listen %s bytes=%d", state, sent);
}

static int pcm_peak(const int16_t *pcm, int samples)
{
    int peak = 0;
    for (int i = 0; i < samples; i++) {
        int v = abs((int)pcm[i]);
        if (v > peak) peak = v;
    }
    return peak;
}

#define AUTO_RELEASE_VOICE_PEAK       450
#define AUTO_RELEASE_MIN_FRAMES       15   /* 60ms frames, about 0.9s */
#define AUTO_RELEASE_SILENCE_FRAMES   18   /* about 1.1s */
#define AUTO_RELEASE_NO_SPEECH_FRAMES 42   /* about 2.5s */
#define AUTO_RELEASE_MAX_FRAMES       200  /* about 12s */
#define MANUAL_MAX_FRAMES             500  /* 手动长按硬上限约 30s：漏松键时兜底，防无限录音卡死 s_recording */

static void mic_task(void *arg)
{
    (void)arg;
    int16_t pcm[OPUS_ENC_SAMPLES];
    uint8_t enc[512];
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);   /* 等待 press */
        esp_err_t mic_err = bsp_audio_mic_start();
        if (mic_err != ESP_OK) {
            ESP_LOGE(TAG, "mic start failed: %s", esp_err_to_name(mic_err));
            s_recording = false;
            s_mic_running = false;
            set_ui_state(XIAOZHI_STATE_IDLE);
            continue;
        }
        /* 进入真正的录音会话：置 running + 心跳。start_recording 的自愈与看门狗
         * 靠这两个量区分“s_recording 悬挂为真但 mic 已 park”与“真在录音”。*/
        s_mic_running = true;
        s_mic_heartbeat_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
        /* barge-in abort 在本任务发送（见 s_abort_pending 声明处的死锁说明） */
        if (s_abort_pending) {
            s_abort_pending = false;
            esp_websocket_client_handle_t ws = s_ws;
            if (ws) {
                const char *abort_msg = "{\"type\":\"abort\"}";
                esp_websocket_client_send_text(ws, abort_msg, strlen(abort_msg),
                                               pdMS_TO_TICKS(1000));
            }
        }
        send_listen("start");
        uint32_t frames = 0;      /* 发送成功的帧数（统计用） */
        uint32_t total_frames = 0;/* 采到的帧数：自动收音判定必须用它——ws 断开后发送
                                   * 全失败，若用 frames 计数，2.5s 无语音/12s 上限永不
                                   * 触发，唤醒词模式会永远卡在"聆听中"动画 */
        uint32_t bytes = 0;
        uint32_t short_reads = 0;
        uint32_t consec_short = 0;
        uint32_t enc_fails = 0;
        uint32_t send_fails = 0;
        uint32_t consec_send_fails = 0;
        int peak = 0;
        uint32_t silence_frames = 0;
        uint32_t voice_frames = 0;
        bool auto_release = s_auto_release;
        TickType_t started = xTaskGetTickCount();
        TickType_t last_log = started;
        while (s_recording) {
            s_mic_heartbeat_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
            if (!s_ws_ready) {
                ESP_LOGW(TAG, "ws lost during recording, stop");
                break;
            }
            int n = bsp_audio_mic_read(pcm, OPUS_ENC_SAMPLES, 100);
            if (n < OPUS_ENC_SAMPLES) {
                short_reads++;
                /* 麦克风持续读不到数据（I2S 异常）：自动收音模式没人松键，
                 * 必须有兜底出口，约 5s 后放弃本轮 */
                if (++consec_short >= 50) {
                    ESP_LOGE(TAG, "mic read starved, abort recording");
                    break;
                }
                continue;
            }
            consec_short = 0;
            total_frames++;
            int frame_peak = pcm_peak(pcm, OPUS_ENC_SAMPLES);
            if (frame_peak > peak) peak = frame_peak;
            if (auto_release) {
                if (frame_peak >= AUTO_RELEASE_VOICE_PEAK) {
                    voice_frames++;
                    silence_frames = 0;
                } else if (total_frames >= AUTO_RELEASE_MIN_FRAMES) {
                    silence_frames++;
                }
            }
            int len = app_opus_encode(pcm, enc, sizeof(enc));
            esp_websocket_client_handle_t ws = s_ws;
            if (len > 0 && ws) {
                /* 有界超时：半断连接下 portMAX_DELAY 会永久阻塞，录音循环退不出、
                 * xiaozhi_task 又因 s_recording 拒绝重连，两头互等成死锁 */
                int sent = esp_websocket_client_send_bin(ws, (const char *)enc, len,
                                                         pdMS_TO_TICKS(1000));
                if (sent >= 0) {
                    frames++;
                    bytes += sent;
                    consec_send_fails = 0;
                } else {
                    send_fails++;
                    if (++consec_send_fails >= 8) {
                        ESP_LOGW(TAG, "ws send failing repeatedly, stop recording");
                        break;
                    }
                }
            } else {
                enc_fails++;
            }
            TickType_t now = xTaskGetTickCount();
            if (now - last_log >= pdMS_TO_TICKS(1000)) {
                ESP_LOGI(TAG, "mic streaming frames=%u bytes=%u peak=%d short=%u enc_fail=%u send_fail=%u",
                         (unsigned)frames, (unsigned)bytes, peak, (unsigned)short_reads,
                         (unsigned)enc_fails, (unsigned)send_fails);
                last_log = now;
            }
            if (auto_release &&
                ((voice_frames > 0 && silence_frames >= AUTO_RELEASE_SILENCE_FRAMES) ||
                 (voice_frames == 0 && total_frames >= AUTO_RELEASE_NO_SPEECH_FRAMES) ||
                 total_frames >= AUTO_RELEASE_MAX_FRAMES)) {
                ESP_LOGI(TAG, "auto release frames=%u voice=%u silence=%u peak=%d",
                         (unsigned)total_frames, (unsigned)voice_frames,
                         (unsigned)silence_frames, peak);
                s_recording = false;
            }
            /* 手动模式硬上限：漏松键（触屏 RELEASE/PRESS_LOST 丢事件、打断时屏幕重建）
             * 时不再无限录音，否则 s_recording 永卡 true、之后所有按键被静默吞掉。*/
            if (!auto_release && total_frames >= MANUAL_MAX_FRAMES) {
                ESP_LOGW(TAG, "manual recording hit %us cap, force stop", MANUAL_MAX_FRAMES * 60 / 1000);
                s_recording = false;
            }
        }
        s_recording = false;   /* break 出来的异常路径也要清标志，别挡住重连 */
        if (s_ws_ready) send_listen("stop");
        bsp_audio_mic_stop();
        s_auto_release = false;
        uint32_t dur_ms = (uint32_t)((xTaskGetTickCount() - started) * portTICK_PERIOD_MS);
        ESP_LOGI(TAG, "mic stop dur=%ums frames=%u bytes=%u peak=%d short=%u enc_fail=%u send_fail=%u",
                 (unsigned)dur_ms, (unsigned)frames, (unsigned)bytes, peak, (unsigned)short_reads,
                 (unsigned)enc_fails, (unsigned)send_fails);
        if (frames == 0) {
            ESP_LOGW(TAG, "no opus frames sent during recording");
        } else if (peak < 200) {
            ESP_LOGW(TAG, "mic peak is very low; check I2S slot/gain or microphone wiring");
        }
        /* 收尾状态按实际情况走：ws 已断→CONNECTING 并催重连；一帧都没发出去→IDLE
         * （服务器没收到音频不会回话，THINKING 只会白等 15s 超时）；正常→THINKING */
        if (!s_ws_ready) {
            set_ui_state(XIAOZHI_STATE_CONNECTING);
            if (s_xiaozhi_task) xTaskNotifyGive(s_xiaozhi_task);
        } else if (frames == 0) {
            set_ui_state(XIAOZHI_STATE_IDLE);
        } else {
            set_ui_state(XIAOZHI_STATE_THINKING);
            s_thinking_since_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
        }
        s_mic_running = false;   /* 会话结束、即将回到 park：清 running 让下次按键能正常/自愈 */
    }
}

/* OTA 任务：未配置→提示；激活中→定时重试直到绑定 */
static void xiaozhi_task(void *arg)
{
    (void)arg;
    int reconnect_fail = 0;   /* 直连重连连续失败计数，达阈值回退 OTA */
    while (1) {
        /* 节能息屏：断开 ws 彻底静默 RF。连接保持时 ping_interval(5s) + TCP 保活
         * 每几秒把 WiFi 从省电态拽起来发包，是息屏后最大的耗电项；而息屏时唤醒词
         * 已停、屏也黑着，没有任何路径能用到这条连接，纯烧电。s_ws_url 保留，
         * 唤醒后 set_suspended(false) notify 本任务，走下方直连重连（亚秒~3s）。*/
        if (s_ws_suspended) {
            if (s_ws && !s_recording) {   /* 录音中不销毁（理论不该发生，防御） */
                ESP_LOGI(TAG, "powersave: close websocket");
                s_ws_ready = false;
                esp_websocket_client_destroy(s_ws);
                s_ws = NULL;
                set_ui_state(XIAOZHI_STATE_CONNECTING);  /* 唤醒瞬间 UI 如实显示重连中 */
            }
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(60000));
            continue;
        }

        app_config_t cfg;
        config_snapshot_copy(&cfg);
        lv_strlcpy(s_ota_url, cfg.xiaozhi_ota_url, sizeof(s_ota_url));
        /* 等待用可被按键唤醒：用户按住说话键但 ws 未就绪时会 notify 本任务，
         * 立刻打断等待去重连，消除“断线空档内按键无响应”。*/
        if (s_ota_url[0] == '\0') {
            set_ui_state(XIAOZHI_STATE_UNCONFIGURED);
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000));
            continue;
        }
        if (!app_wifi_is_connected()) {
            set_ui_state(XIAOZHI_STATE_CONNECTING);
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2000));
            continue;
        }

        /* 已连接：停止 OTA 轮询，仅保活；断线后(s_ws_ready=false)再走下方重连 */
        if (s_ws_ready) {
            /* THINKING 超时自愈：LLM 不响应或 ws 半断时，mic_task 把 state 置 THINKING
             * 后永不回 IDLE，wake_task 一直 waiting → 唤醒词永久失效。超 15s 主动重连
             * ws（配合 ping_interval 双保险），恢复唤醒可用。*/
            if (s_state == XIAOZHI_STATE_THINKING && s_thinking_since_ms &&
                (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS) - s_thinking_since_ms > 15000) {
                ESP_LOGW(TAG, "thinking timeout (LLM no response?), force reconnect");
                s_thinking_since_ms = 0;
                s_ws_ready = false;
                set_ui_state(XIAOZHI_STATE_CONNECTING);
                if (!s_recording) ws_connect();
            }
            /* 录音看门狗：s_recording 悬挂为真但 mic 心跳停摆（mic_task 被 send/LVGL 锁
             * 卡住等异常，手动时长上限管不到的路径）超 35s 强制复位，确保按键不会被
             * “已在录音”永久静默吞掉。正常录音每 60ms 更新心跳，绝不会误触发。*/
            if (s_recording && s_mic_heartbeat_ms &&
                (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS) - s_mic_heartbeat_ms > 35000) {
                ESP_LOGW(TAG, "recording watchdog: mic stalled, force reset s_recording");
                s_recording = false;
                s_auto_release = false;
                if (s_state == XIAOZHI_STATE_LISTENING) set_ui_state(XIAOZHI_STATE_IDLE);
            }
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(3000));
            continue;
        }
        set_ui_state(XIAOZHI_STATE_CONNECTING);

        /* 已激活且已知 ws 端点：直连重连，跳过 OTA HTTP 往返，把“断线→可用”窗口
         * 从数秒压到亚秒级，避免“第一次长按落在重连空档里没录上、第二次才录”。
         * 连续两次直连仍收不到 hello，才清空端点回退到完整 OTA 重新取址/激活。*/
        if (s_ws_url[0] != '\0' && !s_activating) {
            if (!s_recording) ws_connect();   /* 录音中不销毁/重建 s_ws */
            int waited = 0;
            while (!s_ws_ready && waited < 3000) { vTaskDelay(pdMS_TO_TICKS(100)); waited += 100; }
            if (s_ws_ready) {
                reconnect_fail = 0;
            } else if (++reconnect_fail >= 2) {
                reconnect_fail = 0;
                s_ws_url[0] = '\0';           /* 回退：下轮走完整 OTA */
            }
            continue;
        }

        if (ota_check() == ESP_OK && !s_activating) {
            ESP_LOGI(TAG, "activated, ws=%s", s_ws_url);
            if (!s_recording) ws_connect();   /* 录音中不销毁/重建 s_ws */
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(15000));
        } else {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000));  /* 等后台绑定后重试 */
        }
    }
}

static void start_recording(bool auto_release)
{
    ESP_LOGI(TAG, "press ready=%d recording=%d state=%d ota=%d activating=%d ws=%p",
             s_ws_ready ? 1 : 0, s_recording ? 1 : 0, (int)s_state,
             s_ota_url[0] ? 1 : 0, s_activating ? 1 : 0, s_ws);
    if (!s_initialized) {
        ESP_LOGW(TAG, "press ignored: app not initialized");
        return;
    }
    if (!s_ws_ready) {
        if (s_ota_url[0] == '\0') {
            set_ui_state(XIAOZHI_STATE_UNCONFIGURED);
        } else if (!s_activating) {
            set_ui_state(XIAOZHI_STATE_CONNECTING);
            /* 按住却未就绪（常见于服务器空闲断开后的重连空档）：记下意图并
             * 立刻唤醒 xiaozhi_task 抢先重连；连上后 hello 处会自动开始录音。*/
            if (s_talk_held) {
                s_press_pending = true;
                if (s_xiaozhi_task) xTaskNotifyGive(s_xiaozhi_task);
            }
        }
        ESP_LOGW(TAG, "press ignored: websocket not ready");
        return;
    }
    if (s_recording) {
        if (s_mic_running) {
            ESP_LOGI(TAG, "press ignored: already recording");
            return;
        }
        /* s_recording 悬挂为真但 mic_task 已回到 park（未在录音）：上一轮因竞态/
         * 漏清标志留下的“僵尸录音态”。自愈清除并继续开始新录音，避免此后每次
         * 按键都被上面的 already-recording 静默吞掉、彻底录不了音。*/
        ESP_LOGW(TAG, "stale recording flag with mic parked, self-heal and restart");
        s_recording = false;
    }
    /* 仅在播放中按下才打断（barge-in）。只挂标志、由 mic_task 代发：
     * 本函数可能运行在 LVGL 任务（触屏按下），在这里直接 send 需要等 ws 锁，
     * 而 ws 任务持锁分发 TTS 消息时又在等 LVGL 锁，两把锁反序互等即死锁。*/
    s_abort_pending = (s_state == XIAOZHI_STATE_SPEAKING);
    s_recording = true;
    s_auto_release = auto_release;
    set_ui_state(XIAOZHI_STATE_LISTENING);
    if (s_mic_task) xTaskNotifyGive(s_mic_task);
}

void app_xiaozhi_press(void)
{
    /* 录音使用（IO1 长按 / 页内录音图标）唤醒屏幕并重置节能计时。*/
    app_brightness_screen_on();
    app_powersave_notify_activity();
    s_talk_held = true;
    start_recording(false);
}

void app_xiaozhi_release(void)
{
    ESP_LOGI(TAG, "release recording=%d ready=%d", s_recording ? 1 : 0, s_ws_ready ? 1 : 0);
    s_talk_held = false;
    s_press_pending = false;   /* 取消尚未就绪的待开始意图 */
    s_recording = false;       /* mic_task 循环退出后自动发 stop */
    s_auto_release = false;
}

static volatile bool s_wake_paused;   /* 节能息屏：置 true 让 wake_task 自行 release mic+模型 */
static volatile bool s_wake_enabled = true; /* Web 开关：false 时不监听、释放模型 */
static volatile bool s_wake_audio_busy; /* 本地音频播放：避免 WakeNet 抢占解码 CPU */

bool app_xiaozhi_wake_is_allowed(void)
{
    return s_initialized && s_ws_ready && !s_activating && !s_recording &&
           !s_tts_playing && s_state == XIAOZHI_STATE_IDLE && !s_wake_paused &&
           !s_wake_audio_busy && s_wake_enabled;
}

/* 节能息屏或长时间本地音频播放时才释放模型；普通一轮录音/TTS 期间只暂停
 * 麦克风，避免每轮聊天反复 create/destroy WakeNet 导致堆碎片。 */
bool app_xiaozhi_wake_runtime_should_release(void)
{
    return s_wake_paused || s_wake_audio_busy || !s_wake_enabled;
}

/* 节能服务调用：息屏时停唤醒词（wake_task 下轮自行 release，零竞态），
 * 唤醒时恢复（wake_task 下轮自行 wake_runtime_init + mic_start，失败有重试）。*/
void app_xiaozhi_wake_set_enabled(bool enabled) { s_wake_enabled = enabled; }
bool app_xiaozhi_wake_get_enabled(void) { return s_wake_enabled; }
void app_xiaozhi_wake_pause(void)  { s_wake_paused = true; }
void app_xiaozhi_wake_resume(void) { s_wake_paused = false; }

/* 节能息屏挂起/恢复 ws 连接。true：xiaozhi_task 下一轮循环里断开 ws（RF 静默）；
 * false：立刻 notify 任务走直连重连。都只置标志+notify，可从任意任务上下文调。*/
void app_xiaozhi_set_suspended(bool suspended)
{
    s_ws_suspended = suspended;
    if (s_xiaozhi_task) xTaskNotifyGive(s_xiaozhi_task);
}
void app_xiaozhi_wake_set_audio_busy(bool busy) { s_wake_audio_busy = busy; }

void app_xiaozhi_wake_status_snapshot(bool *initialized, bool *ws_ready,
                                      bool *activating, bool *recording,
                                      bool *tts_playing, xiaozhi_state_t *state)
{
    if (initialized) *initialized = s_initialized;
    if (ws_ready) *ws_ready = s_ws_ready;
    if (activating) *activating = s_activating;
    if (recording) *recording = s_recording;
    if (tts_playing) *tts_playing = s_tts_playing;
    if (state) *state = s_state;
}

void app_xiaozhi_wake_trigger(void)
{
    ESP_LOGI(TAG, "wake trigger");
    /* 「你好小智」语音唤醒也唤醒屏幕并重置节能计时。*/
    app_brightness_screen_on();
    app_powersave_notify_activity();
    ui_nav_to_async(12);
    start_recording(true);
}

static void press_cb(void *u) { (void)u; app_xiaozhi_press(); }
static void release_cb(void *u) { (void)u; app_xiaozhi_release(); }

esp_err_t app_xiaozhi_init(void)
{
    if (s_initialized) return ESP_OK;

    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_mac, sizeof(s_mac), "%02x:%02x:%02x:%02x:%02x:%02x",
             mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
    app_config_get_client_id(s_client_id, sizeof(s_client_id));
    ESP_LOGI(TAG, "device-id=%s client-id=%s", s_mac, s_client_id);

    s_cfg_lock = xSemaphoreCreateMutex();
    if (!s_cfg_lock) return ESP_ERR_NO_MEM;
    config_snapshot_refresh();

    lvgl_port_lock();
    ui_xiaozhi_set_press_handler(press_cb, release_cb, NULL);
    ui_xiaozhi_append_message(XIAOZHI_MSG_ASSISTANT, "你好，我是小智，说“你好小智”就能唤醒我。", "");
    ui_xiaozhi_set_state(XIAOZHI_STATE_CONNECTING);
    lvgl_port_unlock();
    ESP_LOGI(TAG, "press handler registered");

    /*
     * The mic task keeps sizeable PCM/Opus frame buffers on its stack. Put that
     * stack in PSRAM so websocket and Wi-Fi can still create internal tasks.
     */
    /* 录音任务：opus_encode 占栈大，放 PSRAM（32KB） */
    BaseType_t mic_ret = xTaskCreatePinnedToCoreWithCaps(mic_task, "xz_mic", 32768, NULL, 5,
                                                         &s_mic_task, tskNO_AFFINITY,
                                                         MALLOC_CAP_SPIRAM);
    if (mic_ret != pdPASS) {
        ESP_LOGE(TAG, "mic task create failed");
        set_ui_state(XIAOZHI_STATE_UNCONFIGURED);
        return ESP_ERR_NO_MEM;
    }

    /* TTS 播放任务：opus_decode 占栈大，同样放 PSRAM（16KB） */
    s_tts_q = xQueueCreate(16, sizeof(tts_pkt_t));
    if (!s_tts_q) {
        ESP_LOGE(TAG, "tts queue create failed");
        return ESP_ERR_NO_MEM;
    }
    BaseType_t tts_ret = xTaskCreatePinnedToCoreWithCaps(tts_task, "xz_tts", 16384, NULL, 5,
                                                          &s_tts_task, tskNO_AFFINITY,
                                                          MALLOC_CAP_SPIRAM);
    if (tts_ret != pdPASS) {
        ESP_LOGE(TAG, "tts task create failed");
        return ESP_ERR_NO_MEM;
    }

    /*
     * Keep NVS access out of this task and run it from PSRAM, leaving internal
     * RAM for Wi-Fi, websocket, and WakeNet task stacks.
     */
    BaseType_t task_ret = xTaskCreatePinnedToCoreWithCaps(xiaozhi_task, "xiaozhi", 6144, NULL, 4,
                                                          &s_xiaozhi_task, tskNO_AFFINITY,
                                                          MALLOC_CAP_SPIRAM);
    if (task_ret != pdPASS) {
        ESP_LOGE(TAG, "xiaozhi task create failed");
        set_ui_state(XIAOZHI_STATE_UNCONFIGURED);
        return ESP_ERR_NO_MEM;
    }
    app_config_register_observer(on_config_changed);
    s_initialized = true;
    return ESP_OK;
}
