#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_host_monitor_format.h"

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
    char b[128];

    CHECK_INT(host_monitor_metrics_url("http://192.168.1.100:9105", b, sizeof(b)), 1);
    CHECK_STR(b, "http://192.168.1.100:9105/api/metrics");
    CHECK_INT(host_monitor_metrics_url("http://192.168.1.100:9105/", b, sizeof(b)), 1);
    CHECK_STR(b, "http://192.168.1.100:9105/api/metrics");
    CHECK_INT(host_monitor_metrics_url("", b, sizeof(b)), 0);
    CHECK_INT(host_monitor_metrics_url("192.168.1.100:9105", b, sizeof(b)), 0);

    CHECK_INT(host_monitor_pct(35.2), 35);
    CHECK_INT(host_monitor_pct(35.6), 36);
    CHECK_INT(host_monitor_pct(-3.0), 0);
    CHECK_INT(host_monitor_pct(120.0), 100);

    host_monitor_format_ghz(b, sizeof(b), 2.11);
    CHECK_STR(b, "2.1 GHz");
    host_monitor_format_ghz(b, sizeof(b), 0.0);
    CHECK_STR(b, "-- GHz");

    host_monitor_format_gb(b, sizeof(b), 19242254336ULL, 25769803776ULL);
    CHECK_STR(b, "18 / 24 GB");
    host_monitor_format_gb(b, sizeof(b), 9800000000ULL, 17179869184ULL);
    CHECK_STR(b, "9.1 / 16 GB");
    host_monitor_format_disk_free(b, sizeof(b), 439313190912ULL, 494384795648ULL);
    CHECK_STR(b, "剩余 51 GB");

    host_monitor_format_mbps(b, sizeof(b), "↑", 8.0);
    CHECK_STR(b, "↑ 1.0 MB/s");
    host_monitor_format_mbps(b, sizeof(b), "↓", 0.8);
    CHECK_STR(b, "↓ 100 KB/s");

    host_monitor_format_uptime(b, sizeof(b), 477360);
    CHECK_STR(b, "运行时间：5 天 12 小时 36 分钟");
    host_monitor_format_uptime(b, sizeof(b), 59);
    CHECK_STR(b, "运行时间：0 天 0 小时 0 分钟");

    return 0;
}
