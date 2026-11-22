#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app_antigravity_stats.h"

static void test_full_payload(void)
{
    const char *json =
        "{"
        "\"ok\":true,\"stale\":false,\"updated_at\":1795315558,\"now\":1795315560,"
        "\"gemini\":{"
          "\"five_hour\":{\"remaining_pct\":97.4,\"used_pct\":2.6,\"resets_at\":1795330448},"
          "\"weekly\":{\"remaining_pct\":92.7,\"used_pct\":7.3,\"resets_at\":1795855690}"
        "},"
        "\"claude_gpt\":{"
          "\"five_hour\":{\"remaining_pct\":100.0,\"used_pct\":0.0,\"resets_at\":1795333558},"
          "\"weekly\":{\"remaining_pct\":100.0,\"used_pct\":0.0,\"resets_at\":1795920358}"
        "},"
        "\"argon\":{"
          "\"weekly\":{\"remaining_pct\":97.0,\"used_pct\":3.0,\"resets_at\":1795857878}"
        "}"
        "}";
    app_antigravity_stats_t st;
    assert(app_antigravity_parse_usage_json(json, &st) == 1);
    assert(st.gemini_5h.have == 1);
    assert(fabs(st.gemini_5h.remain_pct - 97.4) < 0.01);
    assert(st.gemini_5h.reset_at == 1795330448LL);
    assert(st.gemini_7d.have == 1);
    assert(fabs(st.gemini_7d.remain_pct - 92.7) < 0.01);
    assert(st.claude_5h.have == 1);
    assert(fabs(st.claude_5h.remain_pct - 100.0) < 0.01);
    assert(st.claude_7d.have == 1);
    assert(st.argon_7d.have == 1);
    assert(fabs(st.argon_7d.remain_pct - 97.0) < 0.01);
}

static void test_partial_and_error(void)
{
    app_antigravity_stats_t st;
    assert(app_antigravity_parse_usage_json("{\"ok\":false,\"error\":\"fail\"}", &st) == 0);
    assert(app_antigravity_parse_usage_json("{\"ok\":true,\"gemini\":{}}", &st) == 0);
    assert(app_antigravity_parse_usage_json(
        "{\"ok\":true,\"gemini\":{\"five_hour\":{\"remaining_pct\":55.5,\"resets_at\":0}}}",
        &st) == 1);
    assert(st.gemini_5h.have == 1);
    assert(fabs(st.gemini_5h.remain_pct - 55.5) < 0.01);
    assert(st.gemini_7d.have == 0);
    assert(st.argon_7d.have == 0);
}

int main(void)
{
    test_full_payload();
    test_partial_and_error();
    puts("PASS: test_antigravity_stats");
    return 0;
}
