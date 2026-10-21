#ifndef APP_CLAUDE_STATS_H
#define APP_CLAUDE_STATS_H

// sub2api GET /api/v1/keys 返回的消耗字段（取第一个 anthropic 分组的 key）。
// limit<=0 表示不限额；reset_*_at 为 Unix 秒，0 表示缺失。
typedef struct {
    double usage_5h, limit_5h;   // usage_5h / rate_limit_5h
    double usage_1d, limit_1d;   // usage_1d / rate_limit_1d
    double usage_7d, limit_7d;   // usage_7d / rate_limit_7d
    long long reset_5h_at;       // reset_5h_at
    long long reset_7d_at;       // reset_7d_at
} app_claude_stats_t;

// ISO8601（如 2026-10-19T03:25:28.316542+08:00 / ...Z）→ Unix 秒；失败返回 0。
long long app_claude_parse_iso8601(const char *s);
// 解析 /api/v1/keys 响应；成功返回 1。
int app_claude_parse_usage_json(const char *json, app_claude_stats_t *out);

#endif
