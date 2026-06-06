#!/usr/bin/env bash
# Vendor LVGL release/v9.3 into third_party/lvgl from the GitHub tarball.
# Uses curl with resume (-C -) + retries because git clone is unreliable on
# flaky/proxied networks (partial-file / early-EOF). CMakeLists prefers this
# vendored copy and only falls back to a git clone if it is absent.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TARBALL="/tmp/lvgl-v93.tar.gz"
URL="https://codeload.github.com/lvgl/lvgl/tar.gz/refs/heads/release/v9.3"

for i in $(seq 1 30); do
  curl -fL -C - --retry 5 --retry-all-errors --retry-delay 3 -o "$TARBALL" "$URL" && break
  echo "attempt $i dropped, resuming…"; sleep 3
done

rm -rf "$ROOT/third_party/lvgl"
mkdir -p "$ROOT/third_party/lvgl"
tar -xzf "$TARBALL" -C "$ROOT/third_party/lvgl" --strip-components=1
test -f "$ROOT/third_party/lvgl/lvgl.h" && echo "LVGL vendored -> third_party/lvgl"
