#ifndef APP_LIGHTBOX_HOME_H
#define APP_LIGHTBOX_HOME_H

#include <stdbool.h>
#include <stdint.h>

#include "cJSON.h"
#include "mqtt_client.h"

typedef struct {
    esp_mqtt_client_handle_t mqtt;
    const char *up_topic;
    const char *screen_topic;
    const char *base_url;
    const char *token;
    int64_t device_id;
} lightbox_link_t;

void lightbox_home_select(const char *base_url, int64_t device_id);
void lightbox_home_forget(void);
void lightbox_home_connected(const lightbox_link_t *link);
void lightbox_home_disconnected(void);
void lightbox_home_tick(const lightbox_link_t *link);
bool lightbox_home_event(const lightbox_link_t *link, const char *type, const cJSON *data);
bool lightbox_home_direct(const lightbox_link_t *link, const char *type, const cJSON *data);

#endif
