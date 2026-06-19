#include "app_claude_stats.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"

int app_claude_pct(double used, double limit)
{
    if (limit <= 0.0) return 0;
    int p = (int)((used / limit) * 100.0 + 0.5);
    if (p < 0) p = 0;
    if (p > 100) p = 100;
    return p;
}

static int has_item(const cJSON *o, const char *k)
{
    return o && cJSON_IsObject(o) && cJSON_GetObjectItem(o, k) != NULL;
}

static int has_stats_key(const cJSON *o)
{
    return has_item(o, "dailyCostLimit") ||
           has_item(o, "currentDailyCost") ||
           has_item(o, "weeklyOpusCostLimit") ||
           has_item(o, "weeklyOpusCost") ||
           has_item(o, "rateLimitCost") ||
           has_item(o, "currentWindowCost");
}

static const cJSON *find_stats_object(const cJSON *node, int depth)
{
    if (!node || depth < 0) return NULL;
    if (cJSON_IsObject(node) && has_stats_key(node)) return node;

    const cJSON *data = cJSON_IsObject(node) ? cJSON_GetObjectItem(node, "data") : NULL;
    const cJSON *limits = cJSON_IsObject(data) ? cJSON_GetObjectItem(data, "limits") : NULL;
    const cJSON *found = find_stats_object(limits, depth - 1);
    if (found) return found;
    found = find_stats_object(data, depth - 1);
    if (found) return found;

    const cJSON *child = NULL;
    cJSON_ArrayForEach(child, node) {
        found = find_stats_object(child, depth - 1);
        if (found) return found;
    }
    return NULL;
}

static int json_number(const cJSON *o, const char *k, double *out)
{
    if (!o || !k || !out) return 0;
    const cJSON *it = cJSON_GetObjectItem(o, k);
    if (!it) return 0;
    if (cJSON_IsNumber(it)) {
        *out = it->valuedouble;
        return 1;
    }
    if (cJSON_IsString(it) && it->valuestring && it->valuestring[0] != '\0') {
        char *end = NULL;
        double v = strtod(it->valuestring, &end);
        if (end && end != it->valuestring) {
            *out = v;
            return 1;
        }
    }
    return 0;
}

int app_claude_parse_usage_json(const char *json, app_claude_stats_t *out)
{
    if (!json || !out) return 0;

    cJSON *root = cJSON_Parse(json);
    if (!root) return 0;

    const cJSON *stats = find_stats_object(root, 8);
    if (!stats) {
        cJSON_Delete(root);
        return 0;
    }

    double d_limit = 0.0;
    double d_used = 0.0;
    double w_limit = 0.0;
    double w_used = 0.0;
    double window_used = 0.0;
    double rate_limit = 0.0;
    int have_daily = json_number(stats, "dailyCostLimit", &d_limit) |
                     json_number(stats, "currentDailyCost", &d_used);
    int have_week = json_number(stats, "weeklyOpusCostLimit", &w_limit) |
                    json_number(stats, "weeklyOpusCost", &w_used);
    json_number(stats, "currentWindowCost", &window_used);
    json_number(stats, "rateLimitCost", &rate_limit);

    if (!have_daily && !have_week) {
        cJSON_Delete(root);
        return 0;
    }

    memset(out, 0, sizeof(*out));
    snprintf(out->daily_cost, sizeof(out->daily_cost), "$%.4f /$%.2f", d_used, d_limit);
    snprintf(out->week_cost, sizeof(out->week_cost), "$%.4f / $%.2f", w_used, w_limit);
    out->daily_pct = app_claude_pct(d_used, d_limit);
    out->week_pct = app_claude_pct(w_used, w_limit);
    out->window_pct = app_claude_pct(window_used, rate_limit);

    cJSON_Delete(root);
    return 1;
}
