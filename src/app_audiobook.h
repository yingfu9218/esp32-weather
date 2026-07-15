#ifndef APP_AUDIOBOOK_H
#define APP_AUDIOBOOK_H

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 挂载原理图 v2 的 1-bit SDMMC，并启动有声书索引/播放任务。 */
esp_err_t app_audiobook_init(void);

#ifdef __cplusplus
}
#endif

#endif
