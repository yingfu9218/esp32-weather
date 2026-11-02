#!/usr/bin/env bash
# 硬复位 ESP32-S3（不重新烧录，仅通过串口 DTR/RTS 触发 hard reset）
# 用法: tools/reset_esp32.sh [串口]
set -euo pipefail

# 默认串口从 platformio.ini 读取，可用参数或环境变量覆盖
PORT="${1:-${ESP_PORT:-/dev/cu.usbmodem312201}}"

if [[ ! -e "$PORT" ]]; then
  echo "错误：串口 $PORT 不存在，请确认设备已连接" >&2
  echo "当前可用串口：" >&2
  ls /dev/cu.* 2>/dev/null >&2 || true
  exit 1
fi

echo "正在通过 $PORT 硬复位 ESP32-S3 ..."

# 优先用 PlatformIO 内置的 esptool（无需单独安装）
if command -v pio >/dev/null 2>&1; then
  pio pkg exec -- esptool.py --chip esp32s3 --port "$PORT" --after hard_reset run
else
  # 回退：直接调用 esptool
  esptool.py --chip esp32s3 --port "$PORT" --after hard_reset run
fi

echo "复位完成。"
