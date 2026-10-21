#include <math.h>
#include <stdio.h>

#include "app_claude_stats.h"

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "%s:%d check failed: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

int main(void)
{
    app_claude_stats_t s;

    // ISO8601：带小数秒 + 时区偏移 / Z
    CHECK(app_claude_parse_iso8601("2026-10-19T03:25:28.316542+08:00") == 1792351528LL);
    CHECK(app_claude_parse_iso8601("1970-01-01T00:00:00Z") == 0);
    CHECK(app_claude_parse_iso8601("1970-01-02T00:00:00Z") == 86400);
    CHECK(app_claude_parse_iso8601("1970-01-01T08:00:00+08:00") == 0);
    CHECK(app_claude_parse_iso8601("2026-10-22T00:00:00+08:00") == app_claude_parse_iso8601("2026-10-21T16:00:00Z"));
    CHECK(app_claude_parse_iso8601("garbage") == 0);

    const char *real =
        "{\"code\":0,\"data\":{\"items\":["
        "{\"id\":1,\"group\":{\"platform\":\"openai\"},\"usage_1d\":9,\"rate_limit_1d\":9},"
        "{\"id\":15,\"group\":{\"platform\":\"anthropic\"},"
        "\"rate_limit_5h\":25,\"rate_limit_1d\":40,\"rate_limit_7d\":150,"
        "\"usage_5h\":1.3278591,\"usage_1d\":4.9786031,\"usage_7d\":96.5266523,"
        "\"reset_5h_at\":\"2026-10-19T03:25:28.316542+08:00\","
        "\"reset_7d_at\":\"2026-10-22T00:00:00+08:00\"}],\"total\":2}}";
    CHECK(app_claude_parse_usage_json(real, &s) == 1);
    CHECK(fabs(s.usage_1d - 4.9786031) < 1e-9);
    CHECK(fabs(s.usage_5h - 1.3278591) < 1e-9);
    CHECK(fabs(s.usage_7d - 96.5266523) < 1e-9);
    CHECK(s.limit_5h == 25 && s.limit_1d == 40 && s.limit_7d == 150);
    CHECK(s.reset_7d_at == 1792598400LL);              // 2026-10-21T16:00:00Z
    CHECK(s.reset_5h_at == 1792351528LL);

    // 无 anthropic 分组 → 退回第一个；null 限额 → 0（不限额）
    const char *fallback = "{\"data\":{\"items\":[{\"usage_1d\":2.5,\"rate_limit_1d\":null}]}}";
    CHECK(app_claude_parse_usage_json(fallback, &s) == 1);
    CHECK(s.usage_1d == 2.5 && s.limit_1d == 0 && s.reset_5h_at == 0);

    CHECK(app_claude_parse_usage_json("{\"data\":{\"items\":[]}}", &s) == 0);
    CHECK(app_claude_parse_usage_json("{\"data\":{}}", &s) == 0);
    CHECK(app_claude_parse_usage_json("not json", &s) == 0);
    return 0;
}
