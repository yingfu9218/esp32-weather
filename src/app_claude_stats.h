#ifndef APP_CLAUDE_STATS_H
#define APP_CLAUDE_STATS_H

// claudeapi/claudeapi.py GET /api/usage 的 five_hour / seven_day 窗口。
// have_*=0 表示该窗口缺失；reset_*_at 为 Unix 秒，0 表示缺失。
typedef struct {
    int have_5h, have_7d;
    double remain_5h_pct, remain_7d_pct;   // remaining_pct（0-100）
    long long reset_5h_at, reset_7d_at;    // resets_at
} app_claude_stats_t;

// ISO8601（如 2026-10-19T03:25:28.316542+08:00 / ...Z）→ Unix 秒；失败返回 0。
long long app_claude_parse_iso8601(const char *s);
// 解析 /api/usage 响应；ok=true 且至少有一个窗口时返回 1。
int app_claude_parse_usage_json(const char *json, app_claude_stats_t *out);

#endif
