#ifndef BSP_AUDIO_H
#define BSP_AUDIO_H

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define BSP_MIC_SAMPLE_RATE 16000

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t bsp_audio_init(void);                 // 初始化两路 I2S（默认禁用，省电）

esp_err_t bsp_audio_mic_start(void);            // 使能麦克风通道
esp_err_t bsp_audio_mic_stop(void);
// 读取 PCM16 单声道样本，返回实际样本数；阻塞至多 timeout_ms
int bsp_audio_mic_read(int16_t *dst, int max_samples, int timeout_ms);
/* 最近一次麦克风启动以来的 PCM 窄化观测值，仅供诊断。*/
void bsp_audio_mic_signal_snapshot(int *channel, int *preclip_peak, uint32_t *wraps);

esp_err_t bsp_audio_spk_start(int sample_rate); // 按播放采样率使能功放（拉高 CTRL）
esp_err_t bsp_audio_spk_stop(void);             // 关闭功放（拉低 CTRL，消爆音）
// 写入 PCM16 单声道样本，全部写完返回 ESP_OK
esp_err_t bsp_audio_spk_write(const int16_t *src, int samples);
void bsp_audio_set_volume(int level);           // 扬声器输出音量百分比，0-100
int bsp_audio_get_volume(void);

#ifdef __cplusplus
}
#endif

#endif
