#ifndef APP_CODEX_STATS_H
#define APP_CODEX_STATS_H

#include <stddef.h>

// claude-relay-service GET /admin/openai-accounts 中某个账号的 codexUsage。
// *_have=0 表示该窗口数据缺失。reset_*_at 为 Unix 秒，0 表示缺失。
typedef struct {
    int have_5h, have_7d;
    double used_5h_pct, used_7d_pct;   // codexUsage.primary / secondary.usedPercent
    long long reset_5h_at, reset_7d_at; // primary / secondary.resetAt
} app_codex_stats_t;

// 在 data[] 里按 name 精确匹配账号并取其 codexUsage；成功返回 1。
int app_codex_parse_accounts_json(const char *json, const char *name, app_codex_stats_t *out);

// 解析 POST /web/auth/login 响应：token 写入 token（含 '\0'），*expires_s 为有效秒数
// （服务器给毫秒，缺失时为 0）。成功返回 1。
int app_codex_parse_login_json(const char *json, char *token, size_t cap, long long *expires_s);

#endif
