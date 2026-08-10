#include "bsp_audio.h"

#include <stdlib.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define MIC_WS   GPIO_NUM_6
#define MIC_BCLK GPIO_NUM_16
#define MIC_DIN  GPIO_NUM_15
#define SPK_WS   GPIO_NUM_18
#define SPK_BCLK GPIO_NUM_21
#define SPK_DOUT GPIO_NUM_3
#define SPK_CTRL GPIO_NUM_17
#define MIC_READ_BATCH_SAMPLES 128
#define SPK_VOLUME_CHUNK_SAMPLES 256
#define SPK_SCALE_BUFFER_SAMPLES 2880

static const char *TAG = "bsp_audio";
static i2s_chan_handle_t s_rx, s_tx;
static bool s_spk_on;
/* 麦克风(I2S0 RX)会被唤醒词任务(xz_wake)和录音任务(xz_mic)并发使用。
 * 用引用计数保护：任一方调用 mic_stop 都不会把对方仍在使用的 RX 通道关掉。
 * 否则录音开始时唤醒任务一旦释放麦，就会把录音任务正在读的 I2S RX 直接 disable，
 * 表现为"第一次长按录音读不到数据、第二次才正常"——这正是要修的竞态。*/
static portMUX_TYPE s_mic_lock = portMUX_INITIALIZER_UNLOCKED;
static int s_mic_users = 0;       /* 当前持有麦克风的任务数（唤醒+录音可同时持有）*/
static bool s_mic_hw_on = false;  /* I2S RX 硬件实际是否已使能 */
static int s_spk_rate;
static int s_spk_volume = 100;
static int16_t *s_spk_scaled;
static SemaphoreHandle_t s_spk_lock;
static int32_t *s_mic_raw;
static uint32_t s_mic_read_warns;
static int s_mic_ch;   /* 选用的麦克风声道(0=左/1=右)，粘滞，避免逐采样跳变给 wakenet 注入毛刺；默认左(ICS-43434 LR=GND 在左 slot) */
static int s_mic_preclip_peak;
static uint32_t s_mic_wraps;

esp_err_t bsp_audio_init(void)
{
    /* CTRL 脚：默认拉低关闭功放 */
    gpio_config_t io = { .pin_bit_mask = 1ULL << SPK_CTRL, .mode = GPIO_MODE_OUTPUT };
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "ctrl gpio");
    gpio_set_level(SPK_CTRL, 0);

    /* light-sleep 窗口 PM_SLP_DISABLE_GPIO 会把数字脚置高阻。IO17 悬空时 NS4168
     * CTRL 电平漂移可能让功放间歇半导通（毫安级白耗电 + 喇叭沙沙声）；mic 的
     * BCLK/WS 悬空会给 ICS-43434 输入级造成穿通电流，还可能被噪声当时钟把它从
     * 无时钟 sleep 里搅醒。睡眠态统一钉成 input+下拉。放音期间音频路径持
     * NO_LIGHT_SLEEP PM 锁、根本不会进 light-sleep，故不影响播放。*/
    gpio_sleep_set_direction(SPK_CTRL, GPIO_MODE_INPUT);
    gpio_sleep_set_pull_mode(SPK_CTRL, GPIO_PULLDOWN_ONLY);
    gpio_sleep_set_direction(MIC_BCLK, GPIO_MODE_INPUT);
    gpio_sleep_set_pull_mode(MIC_BCLK, GPIO_PULLDOWN_ONLY);
    gpio_sleep_set_direction(MIC_WS, GPIO_MODE_INPUT);
    gpio_sleep_set_pull_mode(MIC_WS, GPIO_PULLDOWN_ONLY);

    /* 麦克风 I2S0 独立 RX 主机（按原理图 v2：ICS-43434 WS=IO6 BCLK=IO16 DIN=IO15，LR=GND）。
     * 主机自行产生 BCLK/WS 驱动麦克风；读 32bit 立体声两 slot、软件选有信号的一路。 */
    i2s_chan_config_t rxc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    rxc.dma_desc_num = 4;
    rxc.dma_frame_num = 240;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&rxc, NULL, &s_rx), TAG, "mic chan");
    i2s_std_config_t rxs = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(BSP_MIC_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = { .mclk = I2S_GPIO_UNUSED, .bclk = MIC_BCLK, .ws = MIC_WS,
                      .dout = I2S_GPIO_UNUSED, .din = MIC_DIN },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &rxs), TAG, "rx init");

    s_mic_raw = heap_caps_malloc(MIC_READ_BATCH_SAMPLES * 2 * sizeof(*s_mic_raw),
                                 MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_mic_raw) return ESP_ERR_NO_MEM;
    /* 音量缩放中转缓冲放 PSRAM：i2s_channel_write 由 CPU 把数据拷进 DMA 描述符，
     * 源缓冲不要求内部 RAM。这 5760B 若占内部 RAM，会挤得 websocket 任务
     * (4096B 栈，必须内部 RAM)创建失败 → 小智永远"连接中"。*/
    s_spk_scaled = heap_caps_malloc(SPK_SCALE_BUFFER_SAMPLES * sizeof(*s_spk_scaled),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_spk_scaled)
        s_spk_scaled = heap_caps_malloc(SPK_SCALE_BUFFER_SAMPLES * sizeof(*s_spk_scaled),
                                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_spk_lock = xSemaphoreCreateMutex();
    if (!s_spk_lock) return ESP_ERR_NO_MEM;
    if (!s_spk_scaled) {
        ESP_LOGW(TAG, "speaker scale buffer unavailable; using chunked writes");
    }

    /* 功放 I2S1 TX：16bit 单声道，采样率运行时按需重配。
     * auto_clear=true：欠载(队列空/网络抖动)时 DMA 自动补零而非重放上一段残留缓冲，
     *   消除播放中途的"嗡嗡/拉链"杂音。
     * 8×512 在 44.1kHz 下约 93ms、24kHz 下约 171ms，可覆盖 SD 卡簇切换、
     * LVGL 刷新和任务调度抖动，避免 DMA 短暂断粮。
     * 不要加大：缓冲占内部 RAM(8×512×2=8KB)，曾试过 1024 帧(+8KB)，直接把
     * sdmmc 读中转缓冲和 websocket 任务栈(均须内部 RAM)挤到分配失败——
     * SD 卡读不出 bookinfo、小智永远"连接中"。音频卡顿应通过消除解码路径
     * 上的阻塞(如播放中写 SD)解决，而非加大 DMA。 */
    i2s_chan_config_t txc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    txc.dma_desc_num = 8;
    txc.dma_frame_num = 512;
    txc.auto_clear = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&txc, &s_tx, NULL), TAG, "tx chan");
    i2s_std_config_t txs = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(24000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = { .mclk = I2S_GPIO_UNUSED, .bclk = SPK_BCLK, .ws = SPK_WS,
                      .dout = SPK_DOUT, .din = I2S_GPIO_UNUSED },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &txs), TAG, "tx init");
    s_spk_rate = 24000;

    ESP_LOGI(TAG, "audio ready (mic %dHz RX-only / spk default 24kHz)", BSP_MIC_SAMPLE_RATE);
    return ESP_OK;
}

esp_err_t bsp_audio_mic_start(void)
{
    taskENTER_CRITICAL(&s_mic_lock);
    if (s_mic_users > 0) {            /* 已有使用者（唤醒或录音），硬件保持开启 */
        s_mic_users++;
        taskEXIT_CRITICAL(&s_mic_lock);
        return ESP_OK;
    }
    bool need_enable = !s_mic_hw_on;
    s_mic_users = 1;
    if (need_enable) s_mic_hw_on = true;   /* 预占，避免并发重复 enable */
    taskEXIT_CRITICAL(&s_mic_lock);

    if (!need_enable) return ESP_OK;
    if (!s_mic_raw) {
        taskENTER_CRITICAL(&s_mic_lock); s_mic_hw_on = false; s_mic_users = 0; taskEXIT_CRITICAL(&s_mic_lock);
        return ESP_ERR_INVALID_STATE;
    }
    s_mic_read_warns = 0;
    s_mic_preclip_peak = 0;
    s_mic_wraps = 0;
    esp_err_t err = i2s_channel_enable(s_rx);
    if (err == ESP_OK) return ESP_OK;
    ESP_LOGE(TAG, "mic enable failed: %s", esp_err_to_name(err));
    taskENTER_CRITICAL(&s_mic_lock); s_mic_hw_on = false; s_mic_users = 0; taskEXIT_CRITICAL(&s_mic_lock);
    return err;
}

esp_err_t bsp_audio_mic_stop(void)
{
    taskENTER_CRITICAL(&s_mic_lock);
    if (s_mic_users <= 0) { taskEXIT_CRITICAL(&s_mic_lock); return ESP_OK; }
    s_mic_users--;
    bool need_disable = (s_mic_users == 0);
    if (need_disable) s_mic_hw_on = false;
    taskEXIT_CRITICAL(&s_mic_lock);

    if (!need_disable) return ESP_OK;   /* 仍有使用者，保持 RX 开启 */
    return i2s_channel_disable(s_rx);
}

int bsp_audio_mic_read(int16_t *dst, int max_samples, int timeout_ms)
{
    taskENTER_CRITICAL(&s_mic_lock);
    bool mic_on = s_mic_users > 0;
    taskEXIT_CRITICAL(&s_mic_lock);
    if (!mic_on || !s_mic_raw || !dst || max_samples <= 0) return 0;
    int got = 0;
    int empty_retries = 0;
    /* 容忍部分读：i2s_channel_read 偶尔带着部分数据返回 TIMEOUT，
     * 把已得数据累加并继续凑满，只有连续多次完全无数据才放弃。 */
    while (got < max_samples) {
        int batch = max_samples - got; if (batch > MIC_READ_BATCH_SAMPLES) batch = MIC_READ_BATCH_SAMPLES;
        size_t br = 0;
        esp_err_t err = i2s_channel_read(s_rx, s_mic_raw, batch * 2 * sizeof(int32_t), &br,
                                         pdMS_TO_TICKS(timeout_ms));
        int n = br / (2 * sizeof(int32_t));
        /* 整段用同一声道，保证波形连贯（wakenet 对频谱敏感，逐采样在 L/R 间跳选会
         * 注入毛刺、导致唤醒"靠运气"）。声道选择带粘滞：仅当另一路明显更强(>2x)才
         * 切换，静音时不抖动，正常通话/唤醒锁定在麦克风所在那一路。*/
        int64_t sumL = 0, sumR = 0;
        for (int i = 0; i < n; i++) {
            sumL += abs((int)(s_mic_raw[i * 2] >> 8));
            sumR += abs((int)(s_mic_raw[i * 2 + 1] >> 8));
        }
        if (sumR > sumL * 2) s_mic_ch = 1;
        else if (sumL > sumR * 2) s_mic_ch = 0;
        for (int i = 0; i < n; i++) {
            int32_t raw = s_mic_raw[i * 2 + s_mic_ch];
            int32_t scaled = raw >> 14; /* 24bit->16bit + gain */
            int magnitude = scaled < 0 ? -scaled : scaled;
            if (magnitude > s_mic_preclip_peak) s_mic_preclip_peak = magnitude;
            if (scaled > INT16_MAX || scaled < INT16_MIN) s_mic_wraps++;
            dst[got + i] = (int16_t)scaled;
        }
        got += n;
        if (n == 0) {
            if (err != ESP_OK && s_mic_read_warns < 5) {
                ESP_LOGW(TAG, "mic read: %s br=%u", esp_err_to_name(err), (unsigned)br);
                s_mic_read_warns++;
            }
            if (++empty_retries >= 4) break;   /* 连续 4 次完全无数据才放弃 */
        } else {
            empty_retries = 0;
        }
    }
    return got;
}

void bsp_audio_mic_signal_snapshot(int *channel, int *preclip_peak, uint32_t *wraps)
{
    taskENTER_CRITICAL(&s_mic_lock);
    if (channel) *channel = s_mic_ch;
    if (preclip_peak) *preclip_peak = s_mic_preclip_peak;
    if (wraps) *wraps = s_mic_wraps;
    taskEXIT_CRITICAL(&s_mic_lock);
}

/* 用静音填满 TX DMA 环。在 i2s_channel_enable() 之前调用，确保功放使能瞬间
 * 放大器面对的是零电平而非 DMA 残留数据，消除开机爆音。 */
static void spk_preload_silence(void)
{
    static const int16_t zeros[256] = {0};
    size_t loaded;
    do {
        loaded = 0;
        i2s_channel_preload_data(s_tx, zeros, sizeof(zeros), &loaded);
    } while (loaded == sizeof(zeros));   /* 装满为止（DMA 满时本次装入 < 请求） */
}

esp_err_t bsp_audio_spk_start(int sample_rate)
{
    if (s_spk_lock) xSemaphoreTake(s_spk_lock, portMAX_DELAY);
    if (sample_rate <= 0) sample_rate = 24000;
    if (s_spk_on && sample_rate == s_spk_rate) {
        if (s_spk_lock) xSemaphoreGive(s_spk_lock);
        return ESP_OK;
    }
    if (s_spk_on) {                       /* 换采样率：先静音功放再重配，避免重配瞬间爆音 */
        gpio_set_level(SPK_CTRL, 0);
        i2s_channel_disable(s_tx);
        s_spk_on = false;
    }
    if (sample_rate != s_spk_rate) {
        i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate);
        esp_err_t err = i2s_channel_reconfig_std_clock(s_tx, &clk);
        if (err != ESP_OK) {
            if (s_spk_lock) xSemaphoreGive(s_spk_lock);
            ESP_LOGE(TAG, "tx reclk: %s", esp_err_to_name(err));
            return err;
        }
        s_spk_rate = sample_rate;
    }
    /* 上电时序：预填静音 → 开 I2S(BCLK/WS+零数据稳定) → 再使能功放，杜绝开机爆音 */
    spk_preload_silence();
    esp_err_t err = i2s_channel_enable(s_tx);
    if (err != ESP_OK) {
        if (s_spk_lock) xSemaphoreGive(s_spk_lock);
        ESP_LOGE(TAG, "tx en: %s", esp_err_to_name(err));
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(2));         /* 让时钟与零电平稳定 */
    gpio_set_level(SPK_CTRL, 1);          /* 对零电平使能功放 */
    vTaskDelay(pdMS_TO_TICKS(5));         /* 等 NS4168 软启动完成 */
    s_spk_on = true;
    if (s_spk_lock) xSemaphoreGive(s_spk_lock);
    return ESP_OK;
}

esp_err_t bsp_audio_spk_stop(void)
{
    if (s_spk_lock) xSemaphoreTake(s_spk_lock, portMAX_DELAY);
    if (!s_spk_on) {
        if (s_spk_lock) xSemaphoreGive(s_spk_lock);
        return ESP_OK;
    }
    /* 下电时序：先推一小段静音把输出拉回零 → 关功放 → 等其进入 shutdown
     * → 最后停 I2S，杜绝末尾直流跳变爆音。 */
    static const int16_t zeros[256] = {0};
    size_t bw;
    for (int i = 0; i < 4; i++)
        i2s_channel_write(s_tx, zeros, sizeof(zeros), &bw, pdMS_TO_TICKS(50));
    gpio_set_level(SPK_CTRL, 0);          /* 先静音功放 */
    vTaskDelay(pdMS_TO_TICKS(3));         /* 等放大器进入 shutdown */
    s_spk_on = false;
    esp_err_t err = i2s_channel_disable(s_tx);
    if (s_spk_lock) xSemaphoreGive(s_spk_lock);
    return err;
}

static esp_err_t spk_write_all(const int16_t *src, int samples)
{
    const uint8_t *data = (const uint8_t *)src;
    size_t total = (size_t)samples * sizeof(int16_t);
    size_t offset = 0;
    while (offset < total) {
        size_t written = 0;
        esp_err_t err = i2s_channel_write(s_tx, data + offset, total - offset,
                                          &written, pdMS_TO_TICKS(1000));
        if (err != ESP_OK) return err;
        if (written == 0) return ESP_ERR_TIMEOUT;
        offset += written;
    }
    return ESP_OK;
}

esp_err_t bsp_audio_spk_write(const int16_t *src, int samples)
{
    if (!s_spk_on || !src || samples <= 0) return ESP_ERR_INVALID_STATE;
    if (s_spk_lock) xSemaphoreTake(s_spk_lock, portMAX_DELAY);
    if (!s_spk_on) {
        if (s_spk_lock) xSemaphoreGive(s_spk_lock);
        return ESP_ERR_INVALID_STATE;
    }
    int volume = s_spk_volume;
    if (volume >= 100) {
        esp_err_t err = spk_write_all(src, samples);
        if (s_spk_lock) xSemaphoreGive(s_spk_lock);
        return err;
    }

    if (s_spk_scaled && samples <= SPK_SCALE_BUFFER_SAMPLES) {
        for (int i = 0; i < samples; i++) {
            s_spk_scaled[i] = (int16_t)((int32_t)src[i] * volume / 100);
        }
        esp_err_t err = spk_write_all(s_spk_scaled, samples);
        if (s_spk_lock) xSemaphoreGive(s_spk_lock);
        return err;
    }

    int16_t scaled[SPK_VOLUME_CHUNK_SAMPLES];
    for (int offset = 0; offset < samples; offset += SPK_VOLUME_CHUNK_SAMPLES) {
        int n = samples - offset;
        if (n > SPK_VOLUME_CHUNK_SAMPLES) n = SPK_VOLUME_CHUNK_SAMPLES;
        for (int i = 0; i < n; i++) {
            int32_t v = (int32_t)src[offset + i] * volume / 100;
            scaled[i] = (int16_t)v;
        }
        esp_err_t err = spk_write_all(scaled, n);
        if (err != ESP_OK) {
            if (s_spk_lock) xSemaphoreGive(s_spk_lock);
            return err;
        }
    }
    if (s_spk_lock) xSemaphoreGive(s_spk_lock);
    return ESP_OK;
}

void bsp_audio_set_volume(int level)
{
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    s_spk_volume = level;
}

int bsp_audio_get_volume(void)
{
    return s_spk_volume;
}
