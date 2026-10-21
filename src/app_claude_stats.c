#include "app_claude_stats.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"

// 公历日期 → 自 1970-01-01 起的天数（Howard Hinnant 算法）。
static long long days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    int yoe = (int)(y - era * 400);
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

long long app_claude_parse_iso8601(const char *s)
{
    int Y, M, D, h, m, sec, n = 0;
    if (!s || sscanf(s, "%d-%d-%dT%d:%d:%d%n", &Y, &M, &D, &h, &m, &sec, &n) != 6) return 0;
    const char *p = s + n;
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') p++;
    }
    long long off = 0;
    if (*p == '+' || *p == '-') {
        int oh = 0, om = 0;
        if (sscanf(p + 1, "%d:%d", &oh, &om) < 1) return 0;
        off = (oh * 3600LL + om * 60LL) * (*p == '-' ? -1 : 1);
    } else if (*p != 'Z' && *p != '\0') {
        return 0;
    }
    return days_from_civil(Y, M, D) * 86400LL + h * 3600LL + m * 60LL + sec - off;
}

// 数值字段；缺失/null 返回 0 且 *found 不置位。
static double num(const cJSON *o, const char *k, int *found)
{
    const cJSON *it = cJSON_GetObjectItem(o, k);
    if (cJSON_IsNumber(it)) {
        *found = 1;
        return it->valuedouble;
    }
    return 0.0;
}

static long long ts(const cJSON *o, const char *k)
{
    const cJSON *it = cJSON_GetObjectItem(o, k);
    return cJSON_IsString(it) ? app_claude_parse_iso8601(it->valuestring) : 0;
}

// 优先选 anthropic 分组的 key（Claude Code），没有则退回第一个。
static const cJSON *pick_item(const cJSON *items)
{
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, items) {
        const cJSON *g = cJSON_GetObjectItem(it, "group");
        const cJSON *pf = cJSON_IsObject(g) ? cJSON_GetObjectItem(g, "platform") : NULL;
        if (cJSON_IsString(pf) && strcmp(pf->valuestring, "anthropic") == 0) return it;
    }
    return cJSON_GetArrayItem(items, 0);
}

int app_claude_parse_usage_json(const char *json, app_claude_stats_t *out)
{
    if (!json || !out) return 0;
    cJSON *root = cJSON_Parse(json);
    if (!root) return 0;

    const cJSON *data = cJSON_GetObjectItem(root, "data");
    const cJSON *items = cJSON_IsObject(data) ? cJSON_GetObjectItem(data, "items") : NULL;
    const cJSON *it = cJSON_IsArray(items) ? pick_item(items) : NULL;
    if (!cJSON_IsObject(it)) {
        cJSON_Delete(root);
        return 0;
    }

    int found = 0;
    app_claude_stats_t s;
    memset(&s, 0, sizeof(s));
    s.usage_5h = num(it, "usage_5h", &found);
    s.usage_1d = num(it, "usage_1d", &found);
    s.usage_7d = num(it, "usage_7d", &found);
    s.limit_5h = num(it, "rate_limit_5h", &found);
    s.limit_1d = num(it, "rate_limit_1d", &found);
    s.limit_7d = num(it, "rate_limit_7d", &found);
    s.reset_5h_at = ts(it, "reset_5h_at");
    s.reset_7d_at = ts(it, "reset_7d_at");
    cJSON_Delete(root);

    if (!found) return 0;
    *out = s;
    return 1;
}
