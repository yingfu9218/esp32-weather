#ifndef APP_HTTP_H
#define APP_HTTP_H

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

// HTTPS GET/POST 到内存缓冲。method_post=false 为 GET。
// header_name/header_value 可为 NULL（无额外头）。body 仅 POST 用。
// 成功时 out 以 '\0' 结尾，*out_len 为字节数。
esp_err_t app_http_fetch(const char *url, bool method_post,
                         const char *header_name, const char *header_value,
                         const char *body,
                         char *out, size_t out_cap, size_t *out_len);

// 同 app_http_fetch，额外返回 HTTP 状态码（传输层失败时为 0）。status_out 可为 NULL。
esp_err_t app_http_fetch_ex(const char *url, bool method_post,
                            const char *header_name, const char *header_value,
                            const char *body,
                            char *out, size_t out_cap, size_t *out_len,
                            int *status_out);

// 设备鉴权 GET，禁止跨地址跳转携带凭据。
esp_err_t app_http_fetch_device(const char *url, const char *token,
                               char *out, size_t out_cap, size_t *out_len, int *status_out);

#endif
