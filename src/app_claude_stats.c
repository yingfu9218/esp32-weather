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

static int window(const cJSON *root, const char *key, double *remain, long long *reset_at)
{
    const cJSON *w = cJSON_GetObjectItem(root, key);
    if (!cJSON_IsObject(w)) return 0;
    const cJSON *r = cJSON_GetObjectItem(w, "remaining_pct");
    if (!cJSON_IsNumber(r)) return 0;
    *remain = r->valuedouble;
    const cJSON *t = cJSON_GetObjectItem(w, "resets_at");
    *reset_at = cJSON_IsNumber(t) ? (long long)t->valuedouble : 0;
    return 1;
}

int app_claude_parse_usage_json(const char *json, app_claude_stats_t *out)
{
    if (!json || !out) return 0;
    cJSON *root = cJSON_Parse(json);
    if (!root) return 0;
    const cJSON *ok = cJSON_GetObjectItem(root, "ok");
    if (!cJSON_IsTrue(ok)) {
        cJSON_Delete(root);
        return 0;
    }
    app_claude_stats_t s;
    memset(&s, 0, sizeof(s));
    s.have_5h = window(root, "five_hour", &s.remain_5h_pct, &s.reset_5h_at);
    s.have_7d = window(root, "seven_day", &s.remain_7d_pct, &s.reset_7d_at);
    cJSON_Delete(root);
    if (!s.have_5h && !s.have_7d) return 0;
    *out = s;
    return 1;
}
