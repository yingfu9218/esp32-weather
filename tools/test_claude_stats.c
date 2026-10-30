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
    CHECK(app_claude_parse_iso8601("1970-01-01T08:00:00+08:00") == 0);
    CHECK(app_claude_parse_iso8601("garbage") == 0);

    // claudeapi.py 的真实响应形态
    const char *real =
        "{\"ok\":true,\"stale\":false,\"updated_at\":1793325338,\"now\":1793325338,"
        "\"five_hour\":{\"remaining_pct\":0.0,\"used_pct\":100.0,\"resets_at\":1793329860,"
        "\"resets_in_s\":4522,\"reset_hhmm\":\"12:11\",\"reset_date\":\"10月30日 12:11\"},"
        "\"seven_day\":{\"remaining_pct\":62.0,\"used_pct\":38.0,\"resets_at\":1793775960,"
        "\"resets_in_s\":450622,\"reset_hhmm\":\"15:06\",\"reset_date\":\"11月4日 15:06\"}}";
    CHECK(app_claude_parse_usage_json(real, &s) == 1);
    CHECK(s.have_5h && s.have_7d);
    CHECK(fabs(s.remain_5h_pct - 0.0) < 1e-9);
    CHECK(fabs(s.remain_7d_pct - 62.0) < 1e-9);
    CHECK(s.reset_5h_at == 1793329860LL);
    CHECK(s.reset_7d_at == 1793775960LL);

    // 单个窗口为 null：另一个仍可用
    CHECK(app_claude_parse_usage_json("{\"ok\":true,\"five_hour\":null,"
          "\"seven_day\":{\"remaining_pct\":10,\"resets_at\":0}}", &s) == 1);
    CHECK(!s.have_5h && s.have_7d && s.reset_7d_at == 0);

    // 失败形态
    CHECK(app_claude_parse_usage_json("{\"ok\":false,\"error\":\"x\"}", &s) == 0);
    CHECK(app_claude_parse_usage_json("{\"ok\":true,\"five_hour\":null,\"seven_day\":null}", &s) == 0);
    CHECK(app_claude_parse_usage_json("not json", &s) == 0);
    CHECK(app_claude_parse_usage_json(NULL, &s) == 0);

    puts("ok");
    return 0;
}
