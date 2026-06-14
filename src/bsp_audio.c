#include "bsp_audio.h"

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#define MIC_WS   GPIO_NUM_6
#define MIC_BCLK GPIO_NUM_16
#define MIC_DIN  GPIO_NUM_15
#define SPK_WS   GPIO_NUM_18
#define SPK_BCLK GPIO_NUM_21
#define SPK_DOUT GPIO_NUM_3
#define SPK_CTRL GPIO_NUM_17

static const char *TAG = "bsp_audio";
static i2s_chan_handle_t s_rx, s_tx;
static bool s_mic_on, s_spk_on;
static int s_spk_rate;

esp_err_t bsp_audio_init(void)
{
    /* CTRL 脚：默认拉低关闭功放 */
    gpio_config_t io = { .pin_bit_mask = 1ULL << SPK_CTRL, .mode = GPIO_MODE_OUTPUT };
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "ctrl gpio");
    gpio_set_level(SPK_CTRL, 0);

    /* 麦克风 I2S0 RX：32bit slot 取高 16bit，单声道左 */
    i2s_chan_config_t rxc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ESP_RETURN_ON_ERROR(i2s_new_channel(&rxc, NULL, &s_rx), TAG, "rx chan");
    i2s_std_config_t rxs = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(BSP_MIC_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = { .mclk = I2S_GPIO_UNUSED, .bclk = MIC_BCLK, .ws = MIC_WS,
                      .dout = I2S_GPIO_UNUSED, .din = MIC_DIN },
    };
    rxs.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &rxs), TAG, "rx init");

    /* 功放 I2S1 TX：16bit 单声道，采样率运行时按需重配 */
    i2s_chan_config_t txc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    ESP_RETURN_ON_ERROR(i2s_new_channel(&txc, &s_tx, NULL), TAG, "tx chan");
    i2s_std_config_t txs = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(24000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = { .mclk = I2S_GPIO_UNUSED, .bclk = SPK_BCLK, .ws = SPK_WS,
                      .dout = SPK_DOUT, .din = I2S_GPIO_UNUSED },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &txs), TAG, "tx init");
    s_spk_rate = 24000;
    ESP_LOGI(TAG, "audio ready (mic %dHz / spk default 24kHz)", BSP_MIC_SAMPLE_RATE);
    return ESP_OK;
}

esp_err_t bsp_audio_mic_start(void)
{
    if (s_mic_on) return ESP_OK;
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_rx), TAG, "rx en");
    s_mic_on = true;
    return ESP_OK;
}

esp_err_t bsp_audio_mic_stop(void)
{
    if (!s_mic_on) return ESP_OK;
    s_mic_on = false;
    return i2s_channel_disable(s_rx);
}

int bsp_audio_mic_read(int16_t *dst, int max_samples, int timeout_ms)
{
    if (!s_mic_on || !dst || max_samples <= 0) return 0;
    int32_t raw[256];
    int got = 0;
    while (got < max_samples) {
        int batch = max_samples - got; if (batch > 256) batch = 256;
        size_t br = 0;
        if (i2s_channel_read(s_rx, raw, batch * sizeof(int32_t), &br,
                             pdMS_TO_TICKS(timeout_ms)) != ESP_OK) break;
        int n = br / sizeof(int32_t);
        for (int i = 0; i < n; i++) dst[got + i] = (int16_t)(raw[i] >> 14); /* 24bit→16bit + 增益 */
        got += n;
        if (n < batch) break;
    }
    return got;
}

esp_err_t bsp_audio_spk_start(int sample_rate)
{
    if (sample_rate <= 0) sample_rate = 24000;
    if (s_spk_on && sample_rate == s_spk_rate) return ESP_OK;
    if (s_spk_on) i2s_channel_disable(s_tx);
    if (sample_rate != s_spk_rate) {
        i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(sample_rate);
        ESP_RETURN_ON_ERROR(i2s_channel_reconfig_std_clock(s_tx, &clk), TAG, "tx reclk");
        s_spk_rate = sample_rate;
    }
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx), TAG, "tx en");
    gpio_set_level(SPK_CTRL, 1);     /* 使能功放 */
    s_spk_on = true;
    return ESP_OK;
}

esp_err_t bsp_audio_spk_stop(void)
{
    if (!s_spk_on) return ESP_OK;
    gpio_set_level(SPK_CTRL, 0);
    s_spk_on = false;
    return i2s_channel_disable(s_tx);
}

esp_err_t bsp_audio_spk_write(const int16_t *src, int samples)
{
    if (!s_spk_on || !src || samples <= 0) return ESP_ERR_INVALID_STATE;
    size_t bw = 0;
    return i2s_channel_write(s_tx, src, samples * sizeof(int16_t), &bw, pdMS_TO_TICKS(1000));
}
