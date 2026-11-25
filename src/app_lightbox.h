#ifndef APP_LIGHTBOX_H
#define APP_LIGHTBOX_H

#include <stdbool.h>
#include "esp_err.h"

#define LIGHTBOX_URL_SIZE 256

typedef struct {
    bool enabled;
    char base_url[LIGHTBOX_URL_SIZE];
    const char *state;
    char mac[18];
    char bind_url[LIGHTBOX_URL_SIZE];
} app_lightbox_status_t;

esp_err_t app_lightbox_init(void);
esp_err_t app_lightbox_configure(bool enabled, const char *base_url);
esp_err_t app_lightbox_get_status(app_lightbox_status_t *out);
void app_lightbox_set_suspended(bool suspended);

#endif
