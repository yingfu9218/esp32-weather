#include <stdio.h>
#include <string.h>

#include "app_codex_stats.h"

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "%s:%d check failed: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

int main(void)
{
    app_codex_stats_t s;
    const char *accounts =
        "{\"success\":true,\"data\":["
        "{\"name\":\"codex_hejian\",\"codexUsage\":{\"primary\":{\"usedPercent\":12,\"resetAt\":\"2026-10-16T10:59:55.582Z\"},"
        "\"secondary\":{\"usedPercent\":15,\"resetAt\":\"2026-10-22T15:27:20.582Z\"}}},"
        "{\"name\":\"codex_c\",\"description\":\"codex_c\",\"codexUsage\":{\"updatedAt\":\"2026-10-19T14:03:57.507Z\","
        "\"primary\":{\"usedPercent\":0,\"resetAfterSeconds\":18000,\"windowMinutes\":300,\"resetAt\":\"2026-10-19T19:03:57.507Z\"},"
        "\"secondary\":{\"usedPercent\":20,\"resetAfterSeconds\":500450,\"windowMinutes\":10080,\"resetAt\":\"2026-10-25T09:04:47.507Z\"}},"
        "\"usage\":{\"daily\":{\"cost\":7.11}}}]}";

    // 必须按 name 精确取 codex_c，而不是第一个账号
    CHECK(app_codex_parse_accounts_json(accounts, "codex_c", &s) == 1);
    CHECK(s.have_5h && s.have_7d);
    CHECK(s.used_5h_pct == 0 && s.used_7d_pct == 20);
    CHECK(s.reset_5h_at == 1792436637LL);   // 2026-10-19T19:03:57Z
    CHECK(s.reset_7d_at == 1792919087LL);   // 2026-10-25T09:04:47Z
    CHECK(app_codex_parse_accounts_json(accounts, "codex_hejian", &s) == 1 && s.used_5h_pct == 12);

    CHECK(app_codex_parse_accounts_json(accounts, "codex_x", &s) == 0);          // 账号不存在
    CHECK(app_codex_parse_accounts_json("{\"data\":[{\"name\":\"codex_c\"}]}", "codex_c", &s) == 0);  // 无 codexUsage
    CHECK(app_codex_parse_accounts_json("{\"data\":{}}", "codex_c", &s) == 0);
    CHECK(app_codex_parse_accounts_json("nope", "codex_c", &s) == 0);

    // 只有 primary 窗口
    const char *only5 = "{\"data\":[{\"name\":\"codex_c\",\"codexUsage\":{\"primary\":{\"usedPercent\":33.4}}}]}";
    CHECK(app_codex_parse_accounts_json(only5, "codex_c", &s) == 1);
    CHECK(s.have_5h && !s.have_7d && s.reset_5h_at == 0);

    char tok[80];
    long long exp = -1;
    CHECK(app_codex_parse_login_json("{\"success\":true,\"token\":\"abc123\",\"expiresIn\":86400000,\"username\":\"admin\"}", tok, sizeof tok, &exp) == 1);
    CHECK(strcmp(tok, "abc123") == 0 && exp == 86400);
    CHECK(app_codex_parse_login_json("{\"data\":{\"token\":\"zz\"}}", tok, sizeof tok, &exp) == 1 && strcmp(tok, "zz") == 0 && exp == 0);
    CHECK(app_codex_parse_login_json("{\"error\":\"Invalid credentials\"}", tok, sizeof tok, &exp) == 0);
    CHECK(app_codex_parse_login_json("{\"token\":\"0123456789\"}", tok, 5, &exp) == 0);   // 放不下
    return 0;
}
