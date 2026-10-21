#include "app_codex_stats.h"

#include <stdio.h>
#include <string.h>

#include "app_claude_stats.h"
#include "cJSON.h"

static int window(const cJSON *usage, const char *key, double *used, long long *reset_at)
{
    const cJSON *w = cJSON_GetObjectItem(usage, key);
    if (!cJSON_IsObject(w)) return 0;
    const cJSON *u = cJSON_GetObjectItem(w, "usedPercent");
    if (!cJSON_IsNumber(u)) return 0;
    *used = u->valuedouble;
    const cJSON *r = cJSON_GetObjectItem(w, "resetAt");
    *reset_at = cJSON_IsString(r) ? app_claude_parse_iso8601(r->valuestring) : 0;
    return 1;
}

int app_codex_parse_accounts_json(const char *json, const char *name, app_codex_stats_t *out)
{
    if (!json || !name || !out) return 0;
    cJSON *root = cJSON_Parse(json);
    if (!root) return 0;

    const cJSON *data = cJSON_GetObjectItem(root, "data");
    const cJSON *acc = NULL, *it = NULL;
    if (cJSON_IsArray(data)) {
        cJSON_ArrayForEach(it, data) {
            const cJSON *n = cJSON_GetObjectItem(it, "name");
            if (cJSON_IsString(n) && strcmp(n->valuestring, name) == 0) {
                acc = it;
                break;
            }
        }
    }
    const cJSON *usage = acc ? cJSON_GetObjectItem(acc, "codexUsage") : NULL;
    if (!cJSON_IsObject(usage)) {
        cJSON_Delete(root);
        return 0;
    }

    app_codex_stats_t s;
    memset(&s, 0, sizeof(s));
    s.have_5h = window(usage, "primary", &s.used_5h_pct, &s.reset_5h_at);
    s.have_7d = window(usage, "secondary", &s.used_7d_pct, &s.reset_7d_at);
    cJSON_Delete(root);

    if (!s.have_5h && !s.have_7d) return 0;
    *out = s;
    return 1;
}

int app_codex_parse_login_json(const char *json, char *token, size_t cap, long long *expires_s)
{
    if (!json || !token || cap == 0) return 0;
    cJSON *root = cJSON_Parse(json);
    if (!root) return 0;
    // 兼容 {token:..} 与 {data:{token:..}}
    const cJSON *src = root;
    const cJSON *data = cJSON_GetObjectItem(root, "data");
    if (cJSON_IsObject(data) && cJSON_GetObjectItem(data, "token")) src = data;
    const cJSON *t = cJSON_GetObjectItem(src, "token");
    const cJSON *e = cJSON_GetObjectItem(src, "expiresIn");
    int ok = cJSON_IsString(t) && t->valuestring && t->valuestring[0] && strlen(t->valuestring) < cap;
    if (ok) {
        snprintf(token, cap, "%s", t->valuestring);
        if (expires_s) {
            double v = cJSON_IsNumber(e) ? e->valuedouble : 0;
            *expires_s = v > 1e6 ? (long long)(v / 1000.0) : (long long)v;   // 服务器给毫秒
        }
    }
    cJSON_Delete(root);
    return ok;
}
