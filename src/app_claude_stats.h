#ifndef APP_CLAUDE_STATS_H
#define APP_CLAUDE_STATS_H

typedef struct {
    char daily_cost[40];
    char week_cost[40];
    int daily_pct;
    int week_pct;
    int window_pct;
} app_claude_stats_t;

int app_claude_pct(double used, double limit);
int app_claude_parse_usage_json(const char *json, app_claude_stats_t *out);

#endif
