#include "app_opus.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "opus.h"

static const char *TAG = "app_opus";
static OpusEncoder *s_enc;
static OpusDecoder *s_dec;
static int s_dec_rate;

esp_err_t app_opus_init(void)
{
    if (s_enc) return ESP_OK;
    int err = 0;
    int size = opus_encoder_get_size(1);
    s_enc = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_enc) return ESP_ERR_NO_MEM;
    err = opus_encoder_init(s_enc, OPUS_ENC_RATE, 1, OPUS_APPLICATION_VOIP);
    if (err != OPUS_OK) { ESP_LOGE(TAG, "enc init %d", err); return ESP_FAIL; }
    opus_encoder_ctl(s_enc, OPUS_SET_BITRATE(24000));
    opus_encoder_ctl(s_enc, OPUS_SET_COMPLEXITY(3));
    opus_encoder_ctl(s_enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    return ESP_OK;
}

esp_err_t app_opus_decoder_reset(int sample_rate)
{
    if (sample_rate <= 0) sample_rate = 24000;
    if (s_dec && sample_rate == s_dec_rate) return ESP_OK;
    if (s_dec) { heap_caps_free(s_dec); s_dec = NULL; }
    int size = opus_decoder_get_size(1);
    s_dec = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_dec) return ESP_ERR_NO_MEM;
    int err = opus_decoder_init(s_dec, sample_rate, 1);
    if (err != OPUS_OK) { ESP_LOGE(TAG, "dec init %d", err); return ESP_FAIL; }
    s_dec_rate = sample_rate;
    return ESP_OK;
}

int app_opus_encode(const int16_t *pcm, uint8_t *out, int out_cap)
{
    if (!s_enc) return -1;
    return opus_encode(s_enc, pcm, OPUS_ENC_SAMPLES, out, out_cap);
}

int app_opus_decode(const uint8_t *in, int in_len, int16_t *pcm, int max_samples)
{
    if (!s_dec) return -1;
    return opus_decode(s_dec, in, in_len, pcm, max_samples, 0);
}
