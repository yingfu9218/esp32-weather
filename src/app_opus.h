#ifndef APP_OPUS_H
#define APP_OPUS_H

#include <stdint.h>
#include "esp_err.h"

#define OPUS_ENC_RATE     16000
#define OPUS_FRAME_MS     60
#define OPUS_ENC_SAMPLES  (OPUS_ENC_RATE / 1000 * OPUS_FRAME_MS)   // 960

esp_err_t app_opus_init(void);                 // 创建编码器（16k）
esp_err_t app_opus_decoder_reset(int sample_rate);  // 按服务器采样率建/重建解码器

// 编码 960 个 PCM16 样本 → opus 包，返回字节数(<0 失败)
int app_opus_encode(const int16_t *pcm, uint8_t *out, int out_cap);
// 解码一个 opus 包 → PCM16，返回样本数(<0 失败)
int app_opus_decode(const uint8_t *in, int in_len, int16_t *pcm, int max_samples);

#endif
