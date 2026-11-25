#include "app_httpd.h"

#include <string.h>

#include "app_config.h"
#include "app_lightbox.h"
#include "app_xiaozhi.h"
#include "cJSON.h"
#include "esp_check.h"
#include "esp_http_server.h"
#include "esp_log.h"

static const char *TAG = "app_httpd";

extern const char bg_html_start[] asm("_binary_bg_html_start");
extern const char bg_html_end[]   asm("_binary_bg_html_end");

#define BODY_MAX 1024

static esp_err_t read_body(httpd_req_t *req, char *buf, size_t cap)
{
    int total = req->content_len;
    if (total <= 0 || total >= (int)cap) return ESP_FAIL;
    int off = 0;
    while (off < total) {
        int r = httpd_req_recv(req, buf + off, total - off);
        if (r <= 0) return ESP_FAIL;
        off += r;
    }
    buf[off] = '\0';
    return ESP_OK;
}

static bool key_matches(const char *candidate)
{
    if (!candidate || candidate[0] == '\0') return false;
    static app_config_t cfg;  // httpd 单线程串行处理；放静态区省栈
    if (app_config_load(&cfg) != ESP_OK) return false;
    if (cfg.web_key[0] == '\0') return false;  // 未设密钥 → 拒绝
    return strcmp(candidate, cfg.web_key) == 0;
}

static esp_err_t root_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, bg_html_start, bg_html_end - bg_html_start - 1);
    return ESP_OK;
}

static esp_err_t login_post(httpd_req_t *req)
{
    char body[BODY_MAX];
    if (read_body(req, body, sizeof(body)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
        return ESP_OK;
    }
    cJSON *root = cJSON_Parse(body);
    const cJSON *key = root ? cJSON_GetObjectItem(root, "key") : NULL;
    bool ok = key && cJSON_IsString(key) && key_matches(key->valuestring);
    cJSON_Delete(root);
    if (!ok) {
        httpd_resp_set_status(req, "401 Unauthorized");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false}");
        return ESP_OK;
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true}");
    return ESP_OK;
}

static bool check_header_key(httpd_req_t *req)
{
    char key[64] = {0};
    if (httpd_req_get_hdr_value_str(req, "X-Web-Key", key, sizeof(key)) != ESP_OK) return false;
    return key_matches(key);
}

static esp_err_t config_get(httpd_req_t *req)
{
    if (!check_header_key(req)) { httpd_resp_set_status(req, "401 Unauthorized"); httpd_resp_sendstr(req, "{}"); return ESP_OK; }
    static app_config_t cfg;  // 含 512B token，放静态区省 httpd 任务栈（httpd 单线程串行处理）
    app_config_load(&cfg);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "weatherRegion", cfg.weather_region);
    cJSON_AddStringToObject(o, "claudeDomain", cfg.claude_domain);
    cJSON_AddStringToObject(o, "antigravityDomain", cfg.antigravity_domain);
    cJSON_AddStringToObject(o, "codexDomain", cfg.codex_domain);
    cJSON_AddStringToObject(o, "codexUser", cfg.codex_user);
    cJSON_AddStringToObject(o, "codexPass", cfg.codex_pass);
    cJSON_AddStringToObject(o, "codexToken", cfg.codex_token);
    cJSON_AddStringToObject(o, "hostIp", cfg.host_ip);
    cJSON_AddStringToObject(o, "xiaozhiOtaUrl", cfg.xiaozhi_ota_url);
    cJSON_AddBoolToObject(o, "wakeEnabled", app_xiaozhi_wake_get_enabled());
    char *txt = cJSON_PrintUnformatted(o);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, txt);
    cJSON_free(txt);
    cJSON_Delete(o);
    return ESP_OK;
}

static void copy_json_str(const cJSON *root, const char *name, char *dst, size_t cap)
{
    const cJSON *it = cJSON_GetObjectItem(root, name);
    if (it && cJSON_IsString(it) && it->valuestring) {
        strncpy(dst, it->valuestring, cap - 1);
        dst[cap - 1] = '\0';
    } else {
        dst[0] = '\0';
    }
}

static esp_err_t config_post(httpd_req_t *req)
{
    if (!check_header_key(req)) { httpd_resp_set_status(req, "401 Unauthorized"); httpd_resp_sendstr(req, "{\"ok\":false}"); return ESP_OK; }
    char body[BODY_MAX];
    if (read_body(req, body, sizeof(body)) != ESP_OK) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body"); return ESP_OK; }
    cJSON *root = cJSON_Parse(body);
    if (!root) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json"); return ESP_OK; }

    static app_config_t cfg;  // 同 config_get
    app_config_load(&cfg);  // 保留 web_key
    copy_json_str(root, "weatherRegion", cfg.weather_region, sizeof(cfg.weather_region));
    copy_json_str(root, "claudeDomain", cfg.claude_domain, sizeof(cfg.claude_domain));
    copy_json_str(root, "antigravityDomain", cfg.antigravity_domain, sizeof(cfg.antigravity_domain));
    copy_json_str(root, "codexDomain", cfg.codex_domain, sizeof(cfg.codex_domain));
    copy_json_str(root, "codexUser", cfg.codex_user, sizeof(cfg.codex_user));
    copy_json_str(root, "codexPass", cfg.codex_pass, sizeof(cfg.codex_pass));
    copy_json_str(root, "codexToken", cfg.codex_token, sizeof(cfg.codex_token));
    copy_json_str(root, "hostIp", cfg.host_ip, sizeof(cfg.host_ip));
    copy_json_str(root, "xiaozhiOtaUrl", cfg.xiaozhi_ota_url, sizeof(cfg.xiaozhi_ota_url));
    const cJSON *we = cJSON_GetObjectItem(root, "wakeEnabled");
    bool wake_set = we && cJSON_IsBool(we);
    bool wake_en = wake_set && cJSON_IsTrue(we);
    cJSON_Delete(root);

    esp_err_t err = app_config_save(&cfg);
    if (err == ESP_OK && wake_set) {
        err = app_config_save_wake_enabled(wake_en);
        if (err == ESP_OK) app_xiaozhi_wake_set_enabled(wake_en);
    }
    ESP_LOGI(TAG, "POST /api/config -> %s", err == ESP_OK ? "ok" : esp_err_to_name(err));
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, err == ESP_OK ? "{\"ok\":true}" : "{\"ok\":false}");
    return ESP_OK;
}

static esp_err_t lightbox_get(httpd_req_t *req)
{
    if (!check_header_key(req)) {
        httpd_resp_set_status(req, "401 Unauthorized");
        return httpd_resp_sendstr(req, "{}");
    }
    app_lightbox_status_t status;
    if (app_lightbox_get_status(&status) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "LightBox unavailable");
    }
    cJSON *obj = cJSON_CreateObject();
    if (!obj) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, NULL);
    cJSON_AddBoolToObject(obj, "enabled", status.enabled);
    cJSON_AddStringToObject(obj, "baseUrl", status.base_url);
    cJSON_AddStringToObject(obj, "state", status.state);
    cJSON_AddStringToObject(obj, "mac", status.mac);
    cJSON_AddStringToObject(obj, "bindUrl", status.bind_url);
    char *body = cJSON_PrintUnformatted(obj);
    cJSON_Delete(obj);
    if (!body) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, NULL);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, body);
    cJSON_free(body);
    return err;
}

static esp_err_t lightbox_post(httpd_req_t *req)
{
    if (!check_header_key(req)) {
        httpd_resp_set_status(req, "401 Unauthorized");
        return httpd_resp_sendstr(req, "{}");
    }
    char body[LIGHTBOX_URL_SIZE + 64];
    if (read_body(req, body, sizeof(body)) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
    }
    cJSON *obj = cJSON_ParseWithOpts(body, NULL, true);
    const cJSON *enabled = cJSON_GetObjectItemCaseSensitive(obj, "enabled");
    const char *base_url = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, "baseUrl"));
    esp_err_t err = cJSON_IsBool(enabled) ? app_lightbox_configure(cJSON_IsTrue(enabled), base_url) : ESP_ERR_INVALID_ARG;
    cJSON_Delete(obj);
    if (err == ESP_ERR_INVALID_ARG) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid settings");
    if (err != ESP_OK) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

esp_err_t app_httpd_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 8080;
    // 默认 4KB：配置保存路径（body[1024] + NVS + 观察者回调）会溢出重启
    config.stack_size = 6144;
    config.lru_purge_enable = true;
    httpd_handle_t server = NULL;
    ESP_RETURN_ON_ERROR(httpd_start(&server, &config), TAG, "httpd_start");

    httpd_uri_t routes[] = {
        { .uri = "/",            .method = HTTP_GET,  .handler = root_get },
        { .uri = "/api/login",   .method = HTTP_POST, .handler = login_post },
        { .uri = "/api/config",  .method = HTTP_GET,  .handler = config_get },
        { .uri = "/api/config",  .method = HTTP_POST, .handler = config_post },
        { .uri = "/api/lightbox", .method = HTTP_GET,  .handler = lightbox_get },
        { .uri = "/api/lightbox", .method = HTTP_POST, .handler = lightbox_post },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        httpd_register_uri_handler(server, &routes[i]);
    }
    ESP_LOGI(TAG, "web admin on :8080");
    return ESP_OK;
}
