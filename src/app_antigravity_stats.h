#ifndef APP_ANTIGRAVITY_STATS_H
#define APP_ANTIGRAVITY_STATS_H

typedef struct {
    int have;
    double remain_pct;   // remaining_pct (0-100)
    long long reset_at;  // resets_at (Unix seconds, 0 if unknown)
} app_agy_bucket_stats_t;

// claudeapi/antigravityapi.py GET /api/usage 的 3 组共 5 个额度窗口。
typedef struct {
    app_agy_bucket_stats_t gemini_5h;
    app_agy_bucket_stats_t gemini_7d;
    app_agy_bucket_stats_t claude_5h;
    app_agy_bucket_stats_t claude_7d;
    app_agy_bucket_stats_t argon_7d;
} app_antigravity_stats_t;

// 解析 /api/usage 响应；ok=true 且至少有一个窗口时返回 1。
int app_antigravity_parse_usage_json(const char *json, app_antigravity_stats_t *out);

#endif
