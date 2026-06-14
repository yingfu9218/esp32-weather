#ifndef APP_HOST_MONITOR_FORMAT_H
#define APP_HOST_MONITOR_FORMAT_H

#include <stddef.h>
#include <stdint.h>

int host_monitor_metrics_url(const char *base, char *out, size_t cap);
int host_monitor_pct(double value);
void host_monitor_format_ghz(char *out, size_t cap, double ghz);
void host_monitor_format_gb(char *out, size_t cap, uint64_t used_bytes, uint64_t total_bytes);
void host_monitor_format_disk_free(char *out, size_t cap, uint64_t used_bytes, uint64_t total_bytes);
// 输入仍为 API 返回的 Mbps，显示为用户更习惯的 KB/s 或 MB/s。
void host_monitor_format_mbps(char *out, size_t cap, const char *arrow, double mbps);
void host_monitor_format_uptime(char *out, size_t cap, uint64_t uptime_seconds);

#endif
