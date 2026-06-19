#include <stdio.h>
#include <string.h>

#include "app_claude_stats.h"

#define CHECK_STR(got, want) do { \
    if (strcmp((got), (want)) != 0) { \
        fprintf(stderr, "%s:%d got '%s', want '%s'\n", __FILE__, __LINE__, (got), (want)); \
        return 1; \
    } \
} while (0)

#define CHECK_INT(got, want) do { \
    if ((got) != (want)) { \
        fprintf(stderr, "%s:%d got %d, want %d\n", __FILE__, __LINE__, (got), (want)); \
        return 1; \
    } \
} while (0)

int main(void)
{
    app_claude_stats_t stats;

    const char *flat_string_numbers =
        "{\"code\":0,\"data\":{"
        "\"dailyCostLimit\":\"40\","
        "\"currentDailyCost\":\"18.3220\","
        "\"weeklyOpusCostLimit\":\"200\","
        "\"weeklyOpusCost\":\"35.75\","
        "\"rateLimitCost\":\"5\","
        "\"currentWindowCost\":\"1.25\""
        "}}";

    CHECK_INT(app_claude_parse_usage_json(flat_string_numbers, &stats), 1);
    CHECK_STR(stats.daily_cost, "$18.3220 /$40.00");
    CHECK_STR(stats.week_cost, "$35.7500 / $200.00");
    CHECK_INT(stats.daily_pct, 46);
    CHECK_INT(stats.week_pct, 18);
    CHECK_INT(stats.window_pct, 25);

    const char *nested_numbers =
        "{\"data\":{\"limits\":{"
        "\"dailyCostLimit\":40,"
        "\"currentDailyCost\":18.8,"
        "\"weeklyOpusCostLimit\":200,"
        "\"weeklyOpusCost\":42,"
        "\"rateLimitCost\":5,"
        "\"currentWindowCost\":10"
        "}}}";

    CHECK_INT(app_claude_parse_usage_json(nested_numbers, &stats), 1);
    CHECK_STR(stats.daily_cost, "$18.8000 /$40.00");
    CHECK_STR(stats.week_cost, "$42.0000 / $200.00");
    CHECK_INT(stats.daily_pct, 47);
    CHECK_INT(stats.week_pct, 21);
    CHECK_INT(stats.window_pct, 100);

    CHECK_INT(app_claude_parse_usage_json("{\"data\":{}}", &stats), 0);

    return 0;
}
