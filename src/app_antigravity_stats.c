#include "app_antigravity_stats.h"

#include <string.h>

#include "cJSON.h"

static void parse_bucket(const cJSON *group, const char *key, app_agy_bucket_stats_t *out)
{
    if (!cJSON_IsObject(group) || !out) return;
    const cJSON *b = cJSON_GetObjectItem(group, key);
    if (!cJSON_IsObject(b)) return;
    const cJSON *r = cJSON_GetObjectItem(b, "remaining_pct");
    if (!cJSON_IsNumber(r)) return;
    out->have = 1;
    out->remain_pct = r->valuedouble;
    const cJSON *t = cJSON_GetObjectItem(b, "resets_at");
    out->reset_at = cJSON_IsNumber(t) ? (long long)t->valuedouble : 0;
}

int app_antigravity_parse_usage_json(const char *json, app_antigravity_stats_t *out)
{
    if (!json || !out) return 0;
    cJSON *root = cJSON_Parse(json);
    if (!root) return 0;
    const cJSON *ok = cJSON_GetObjectItem(root, "ok");
    if (!cJSON_IsTrue(ok)) {
        cJSON_Delete(root);
        return 0;
    }

    app_antigravity_stats_t s;
    memset(&s, 0, sizeof(s));

    const cJSON *gemini = cJSON_GetObjectItem(root, "gemini");
    parse_bucket(gemini, "five_hour", &s.gemini_5h);
    parse_bucket(gemini, "weekly", &s.gemini_7d);

    const cJSON *claude = cJSON_GetObjectItem(root, "claude_gpt");
    parse_bucket(claude, "five_hour", &s.claude_5h);
    parse_bucket(claude, "weekly", &s.claude_7d);

    const cJSON *argon = cJSON_GetObjectItem(root, "argon");
    parse_bucket(argon, "weekly", &s.argon_7d);

    cJSON_Delete(root);
    if (!s.gemini_5h.have && !s.gemini_7d.have &&
        !s.claude_5h.have && !s.claude_7d.have && !s.argon_7d.have) {
        return 0;
    }
    *out = s;
    return 1;
}
