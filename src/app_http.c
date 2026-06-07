#include "app_http.h"

#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"

static const char *TAG = "app_http";

typedef struct { char *buf; size_t cap; size_t len; } accum_t;

static esp_err_t on_event(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_DATA) {
        accum_t *a = (accum_t *)evt->user_data;
        if (a && a->len + evt->data_len < a->cap) {
            memcpy(a->buf + a->len, evt->data, evt->data_len);
            a->len += evt->data_len;
        }
    }
    return ESP_OK;
}

esp_err_t app_http_fetch(const char *url, bool method_post,
                         const char *header_name, const char *header_value,
                         const char *body,
                         char *out, size_t out_cap, size_t *out_len)
{
    if (!url || !out || out_cap == 0) return ESP_ERR_INVALID_ARG;
    accum_t acc = { .buf = out, .cap = out_cap, .len = 0 };

    esp_http_client_config_t cfg = {
        .url = url,
        .method = method_post ? HTTP_METHOD_POST : HTTP_METHOD_GET,
        .event_handler = on_event,
        .user_data = &acc,
        .timeout_ms = 10000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 2048,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return ESP_FAIL;

    if (header_name && header_value) esp_http_client_set_header(cli, header_name, header_value);
    if (method_post) {
        esp_http_client_set_header(cli, "Content-Type", "application/json");
        esp_http_client_set_post_field(cli, body ? body : "", body ? strlen(body) : 0);
    }

    esp_err_t err = esp_http_client_perform(cli);
    int status = esp_http_client_get_status_code(cli);
    esp_http_client_cleanup(cli);

    if (err != ESP_OK) { ESP_LOGW(TAG, "%s: %s", url, esp_err_to_name(err)); return err; }
    if (status != 200) { ESP_LOGW(TAG, "%s: HTTP %d", url, status); return ESP_FAIL; }
    out[acc.len] = '\0';
    if (out_len) *out_len = acc.len;
    return ESP_OK;
}
