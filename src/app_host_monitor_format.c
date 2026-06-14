#include "app_host_monitor_format.h"

#include <stdio.h>
#include <string.h>

#define METRICS_PATH "/api/metrics"
#define GIB_BYTES 1073741824.0

static int has_scheme(const char *s)
{
    return s && (strncmp(s, "http://", 7) == 0 || strncmp(s, "https://", 8) == 0);
}

int host_monitor_metrics_url(const char *base, char *out, size_t cap)
{
    if (!base || !out || cap == 0 || base[0] == '\0' || !has_scheme(base)) return 0;

    size_t len = strlen(base);
    while (len > 0 && base[len - 1] == '/') len--;
    if (len == 0) return 0;

    int n = snprintf(out, cap, "%.*s%s", (int)len, base, METRICS_PATH);
    return n > 0 && (size_t)n < cap;
}

int host_monitor_pct(double value)
{
    if (value <= 0.0) return 0;
    if (value >= 100.0) return 100;
    return (int)(value + 0.5);
}

void host_monitor_format_ghz(char *out, size_t cap, double ghz)
{
    if (!out || cap == 0) return;
    if (ghz <= 0.0) {
        snprintf(out, cap, "-- GHz");
        return;
    }
    snprintf(out, cap, "%.1f GHz", ghz);
}

static void format_gb_value(char *out, size_t cap, double gb)
{
    if (gb < 10.0) snprintf(out, cap, "%.1f", gb);
    else snprintf(out, cap, "%.0f", gb);
}

void host_monitor_format_gb(char *out, size_t cap, uint64_t used_bytes, uint64_t total_bytes)
{
    if (!out || cap == 0) return;
    if (total_bytes == 0) {
        snprintf(out, cap, "-- / -- GB");
        return;
    }

    char used[16];
    char total[16];
    format_gb_value(used, sizeof(used), (double)used_bytes / GIB_BYTES);
    format_gb_value(total, sizeof(total), (double)total_bytes / GIB_BYTES);
    snprintf(out, cap, "%s / %s GB", used, total);
}

void host_monitor_format_disk_free(char *out, size_t cap, uint64_t used_bytes, uint64_t total_bytes)
{
    if (!out || cap == 0) return;
    if (total_bytes == 0 || used_bytes > total_bytes) {
        snprintf(out, cap, "剩余 -- GB");
        return;
    }

    char free_gb[16];
    format_gb_value(free_gb, sizeof(free_gb), (double)(total_bytes - used_bytes) / GIB_BYTES);
    snprintf(out, cap, "剩余 %s GB", free_gb);
}

void host_monitor_format_mbps(char *out, size_t cap, const char *arrow, double mbps)
{
    if (!out || cap == 0) return;
    if (!arrow) arrow = "";
    if (mbps < 0.0) mbps = 0.0;
    double mb_per_sec = mbps / 8.0;
    if (mb_per_sec >= 1.0) {
        snprintf(out, cap, "%s %.1f MB/s", arrow, mb_per_sec);
        return;
    }
    double kb_per_sec = mbps * 1000.0 / 8.0;
    snprintf(out, cap, "%s %.0f KB/s", arrow, kb_per_sec);
}

void host_monitor_format_uptime(char *out, size_t cap, uint64_t uptime_seconds)
{
    if (!out || cap == 0) return;
    uint64_t minutes = uptime_seconds / 60;
    uint64_t days = minutes / (24 * 60);
    uint64_t hours = (minutes / 60) % 24;
    uint64_t mins = minutes % 60;
    snprintf(out, cap, "运行时间：%llu 天 %llu 小时 %llu 分钟",
             (unsigned long long)days,
             (unsigned long long)hours,
             (unsigned long long)mins);
}
