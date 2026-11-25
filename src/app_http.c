#include "app_http.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_check.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "miniz.h"

static const char *TAG = "app_http";
static SemaphoreHandle_t s_http_lock;
static portMUX_TYPE s_http_lock_mux = portMUX_INITIALIZER_UNLOCKED;

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    bool gzip;
    bool overflow;
} accum_t;

static const uint8_t *gzip_payload(const uint8_t *buf, size_t len, size_t *payload_len)
{
    if (!buf || len < 18 || buf[0] != 0x1f || buf[1] != 0x8b || buf[2] != 8) return NULL;

    uint8_t flg = buf[3];
    size_t pos = 10;
    if (flg & 0x04) {
        if (pos + 2 > len) return NULL;
        size_t xlen = (size_t)buf[pos] | ((size_t)buf[pos + 1] << 8);
        pos += 2 + xlen;
    }
    if (flg & 0x08) {
        while (pos < len && buf[pos++] != 0) {}
    }
    if (flg & 0x10) {
        while (pos < len && buf[pos++] != 0) {}
    }
    if (flg & 0x02) pos += 2;
    if (pos + 8 > len) return NULL;

    *payload_len = len - pos - 8;  // gzip footer: CRC32 + ISIZE
    return buf + pos;
}

static esp_err_t maybe_gunzip(accum_t *acc)
{
    if (!acc || acc->len == 0) return ESP_OK;
    bool magic = acc->len >= 2 && (uint8_t)acc->buf[0] == 0x1f && (uint8_t)acc->buf[1] == 0x8b;
    if (!acc->gzip && !magic) return ESP_OK;

    size_t payload_len = 0;
    const uint8_t *payload = gzip_payload((const uint8_t *)acc->buf, acc->len, &payload_len);
    if (!payload) {
        ESP_LOGW(TAG, "invalid gzip response");
        return ESP_FAIL;
    }

    uint8_t *compressed = malloc(payload_len);
    if (!compressed) return ESP_ERR_NO_MEM;
    memcpy(compressed, payload, payload_len);

    size_t out_len = tinfl_decompress_mem_to_mem(acc->buf, acc->cap - 1,
                                                 compressed, payload_len,
                                                 TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    free(compressed);
    if (out_len == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED) {
        ESP_LOGW(TAG, "gzip inflate failed (%u bytes)", (unsigned)acc->len);
        return ESP_FAIL;
    }
    acc->len = out_len;
    acc->buf[acc->len] = '\0';
    return ESP_OK;
}

static esp_err_t on_event(esp_http_client_event_t *evt)
{
    accum_t *a = (accum_t *)evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_HEADER && a && evt->header_key && evt->header_value) {
        if (strcasecmp(evt->header_key, "Content-Encoding") == 0 &&
            strcasecmp(evt->header_value, "gzip") == 0) {
            a->gzip = true;
        }
    } else if (evt->event_id == HTTP_EVENT_ON_DATA) {
        if (a && a->len + evt->data_len < a->cap) {
            memcpy(a->buf + a->len, evt->data, evt->data_len);
            a->len += evt->data_len;
        } else if (a) {
            a->overflow = true;
            ESP_LOGW(TAG, "response too large for buffer");
            return ESP_FAIL;
        }
    }
    return ESP_OK;
}

static esp_err_t ensure_http_lock(void)
{
    if (s_http_lock) return ESP_OK;

    portENTER_CRITICAL(&s_http_lock_mux);
    if (!s_http_lock) s_http_lock = xSemaphoreCreateMutex();
    portEXIT_CRITICAL(&s_http_lock_mux);

    return s_http_lock ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t app_http_fetch(const char *url, bool method_post,
                         const char *header_name, const char *header_value,
                         const char *body,
                         char *out, size_t out_cap, size_t *out_len)
{
    return app_http_fetch_ex(url, method_post, header_name, header_value, body,
                             out, out_cap, out_len, NULL);
}

static esp_err_t fetch_ex(const char *url, bool method_post,
                            const char *header_name, const char *header_value,
                            const char *body,
                            char *out, size_t out_cap, size_t *out_len,
                            int *status_out, bool disable_redirect)
{
    if (status_out) *status_out = 0;
    if (!url || !out || out_cap == 0) return ESP_ERR_INVALID_ARG;
    ESP_RETURN_ON_ERROR(ensure_http_lock(), TAG, "http lock");
    xSemaphoreTake(s_http_lock, portMAX_DELAY);

    accum_t acc = { .buf = out, .cap = out_cap, .len = 0 };
    ESP_LOGI(TAG, "fetch %s, free_heap=%u largest_8bit=%u",
             url,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));

    esp_http_client_config_t cfg = {
        .url = url,
        .method = method_post ? HTTP_METHOD_POST : HTTP_METHOD_GET,
        .event_handler = on_event,
        .user_data = &acc,
        .timeout_ms = 10000,
        .disable_auto_redirect = disable_redirect,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 2048,       // rx：部分服务响应头很长（如 CSP）
        .buffer_size_tx = 1024,    // tx：默认 512 装不下 ~350 字符的 Bearer token
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) {
        xSemaphoreGive(s_http_lock);
        return ESP_FAIL;
    }

    if (header_name && header_value) esp_http_client_set_header(cli, header_name, header_value);
    if (method_post) {
        esp_http_client_set_header(cli, "Content-Type", "application/json");
        esp_http_client_set_post_field(cli, body ? body : "", body ? strlen(body) : 0);
    }

    esp_err_t err = esp_http_client_perform(cli);
    int status = esp_http_client_get_status_code(cli);
    esp_http_client_cleanup(cli);
    if (status_out && err == ESP_OK) *status_out = status;

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s: %s", url, esp_err_to_name(err));
        xSemaphoreGive(s_http_lock);
        return err;
    }
    if (status != 200) {
        ESP_LOGW(TAG, "%s: HTTP %d", url, status);
        xSemaphoreGive(s_http_lock);
        return ESP_FAIL;
    }
    if (acc.overflow) {
        ESP_LOGW(TAG, "%s: response truncated", url);
        xSemaphoreGive(s_http_lock);
        return ESP_ERR_NO_MEM;
    }
    out[acc.len] = '\0';
    err = maybe_gunzip(&acc);
    if (err != ESP_OK) {
        xSemaphoreGive(s_http_lock);
        return err;
    }
    ESP_LOGI(TAG, "%s: HTTP %d, %u bytes%s", url, status, (unsigned)acc.len,
             acc.gzip ? " (gzip decoded)" : "");
    if (out_len) *out_len = acc.len;
    xSemaphoreGive(s_http_lock);
    return ESP_OK;
}

esp_err_t app_http_fetch_ex(const char *url, bool method_post,
                            const char *header_name, const char *header_value,
                            const char *body, char *out, size_t out_cap, size_t *out_len,
                            int *status_out)
{
    return fetch_ex(url, method_post, header_name, header_value, body,
                    out, out_cap, out_len, status_out, false);
}

esp_err_t app_http_fetch_device(const char *url, const char *token,
                               char *out, size_t out_cap, size_t *out_len, int *status_out)
{
    if (!token || !*token) return ESP_ERR_INVALID_ARG;
    return fetch_ex(url, false, "X-Device-Auth", token, NULL,
                    out, out_cap, out_len, status_out, true);
}
