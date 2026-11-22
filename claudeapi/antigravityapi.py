#!/usr/bin/env python3
"""Antigravity 订阅用量（剩余额度）监控接口，无需鉴权，仅依赖标准库。

数据源：官方 Antigravity CLI（不消耗 token）
    agy -p "/usage" --output-format json --print-timeout 15s

运行：
    python3 antigravityapi.py [--host 0.0.0.0] [--port 8788] [--ttl 300]

接口：
    GET /api/usage   返回 JSON（见下）
    GET /healthz     返回 ok

返回示例：
    {
      "ok": true,
      "stale": false,
      "updated_at": 1795315558,
      "now": 1795315560,
      "gemini": {
        "five_hour": {
          "remaining_pct": 97.4,
          "used_pct": 2.6,
          "resets_at": 1795330448,
          "resets_in_s": 14888,
          "reset_hhmm": "15:54",
          "reset_date": "11月22日 15:54"
        },
        "weekly": { ... }
      },
      "claude_gpt": {
        "five_hour": { ... },
        "weekly": { ... }
      },
      "argon": {
        "weekly": { ... }
      }
    }
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

DEFAULT_CACHE_TTL_S = 300  # 建议 >= 5 分钟，避免高频调用 agy
AGY_TIMEOUT_S = 20

_lock = threading.Lock()
_cache = {"at": 0.0, "data": None}
_agy_bin = None
_cache_ttl_s = DEFAULT_CACHE_TTL_S


def _find_agy():
    if _agy_bin:
        return _agy_bin
    found = shutil.which("agy")
    if found:
        return found
    for candidate in (
        os.path.expanduser("~/.local/bin/agy"),
        "/usr/local/bin/agy",
        "/opt/homebrew/bin/agy",
    ):
        if os.path.isfile(candidate) and os.access(candidate, os.X_OK):
            return candidate
    raise RuntimeError("找不到 agy CLI（请先安装并登录 Antigravity CLI，或通过 --agy 指定路径）")


def _parse_iso(s):
    """ISO8601 → Unix 秒；失败返回 0。"""
    if not s:
        return 0
    try:
        s = re.sub(r"\.\d+", "", s.replace("Z", "+00:00"))
        return int(datetime.fromisoformat(s).timestamp())
    except ValueError:
        return 0


def _fetch_usage():
    agy = _find_agy()
    res = subprocess.run(
        [agy, "-p", "/usage", "--output-format", "json", "--print-timeout", "15s"],
        capture_output=True,
        text=True,
        timeout=AGY_TIMEOUT_S,
    )
    if res.returncode != 0:
        err = (res.stderr or res.stdout or "").strip()
        raise RuntimeError("agy 退出码 %d: %s" % (res.returncode, err[:200]))
    try:
        raw = json.loads(res.stdout)
    except ValueError as e:
        raise RuntimeError("agy 输出不是合法 JSON: %s" % e)
    if raw.get("status") != "SUCCESS":
        raise RuntimeError("agy 返回状态异常: %s" % raw.get("status"))
    return raw


def _bucket(b, now):
    """把 agy 的 bucket 转成统一窗口格式。"""
    if not isinstance(b, dict) or b.get("remaining_fraction") is None:
        return None
    frac = max(0.0, min(1.0, float(b["remaining_fraction"])))
    remain = round(frac * 100.0, 1)
    used = round(100.0 - remain, 1)
    reset = _parse_iso(b.get("reset_time"))
    out = {
        "id": b.get("id", ""),
        "window": b.get("window", ""),
        "remaining_pct": remain,
        "used_pct": used,
        "resets_at": reset,
        "resets_in_s": max(0, reset - now) if reset else 0,
        "reset_hhmm": "",
        "reset_date": "",
    }
    if reset:
        t = datetime.fromtimestamp(reset)  # 本机本地时区
        out["reset_hhmm"] = t.strftime("%H:%M")
        out["reset_date"] = "%d月%d日 %s" % (t.month, t.day, t.strftime("%H:%M"))
    return out


def _build(raw, fetched_at, stale):
    now = int(time.time())
    groups = raw.get("command", {}).get("data", {}).get("groups", [])

    gemini = {"five_hour": None, "weekly": None}
    claude_gpt = {"five_hour": None, "weekly": None}
    argon = {"weekly": None}

    for g in groups:
        gname = (g.get("name") or "").lower()
        for b in g.get("buckets", []):
            bid = (b.get("id") or "").lower()
            win = (b.get("window") or "").lower()
            item = _bucket(b, now)
            if not item:
                continue

            if "argon" in bid or "argon" in gname:
                if win == "weekly" or argon["weekly"] is None:
                    argon["weekly"] = item
            elif bid.startswith("3p-") or "claude" in gname or "gpt" in gname:
                if win == "5h":
                    claude_gpt["five_hour"] = item
                elif win == "weekly":
                    claude_gpt["weekly"] = item
            elif bid.startswith("gemini-") or "gemini" in gname:
                if win == "5h":
                    gemini["five_hour"] = item
                elif win == "weekly":
                    gemini["weekly"] = item

    return {
        "ok": True,
        "stale": stale,
        "updated_at": int(fetched_at),
        "now": now,
        "gemini": gemini,
        "claude_gpt": claude_gpt,
        "argon": argon,
    }


def get_usage():
    with _lock:
        now = time.time()
        if _cache["data"] is not None and now - _cache["at"] < _cache_ttl_s:
            return _build(_cache["data"], _cache["at"], False)
        try:
            _cache["data"] = _fetch_usage()
            _cache["at"] = now
            return _build(_cache["data"], now, False)
        except Exception as e:
            if _cache["data"] is not None:  # 上游失败：返回旧数据并标记 stale
                res = _build(_cache["data"], _cache["at"], True)
                res["error"] = str(e)
                return res
            raise


class Handler(BaseHTTPRequestHandler):
    def _send(self, code, body, ctype="application/json; charset=utf-8"):
        data = body if isinstance(body, bytes) else body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path == "/healthz":
            return self._send(200, "ok", "text/plain")
        if path in ("/", "/api/usage"):
            try:
                res = get_usage()
                return self._send(200, json.dumps(res, ensure_ascii=False))
            except Exception as e:
                return self._send(502, json.dumps({"ok": False, "error": str(e)}, ensure_ascii=False))
        self._send(404, json.dumps({"ok": False, "error": "not found"}))

    def log_message(self, fmt, *args):
        sys.stderr.write("%s %s\n" % (datetime.now().strftime("%H:%M:%S"), fmt % args))


def main():
    global _agy_bin, _cache_ttl_s
    ap = argparse.ArgumentParser(description="Antigravity 用量监控接口")
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("--port", type=int, default=8788)
    ap.add_argument("--ttl", type=int, default=DEFAULT_CACHE_TTL_S, help="缓存秒数，默认 300")
    ap.add_argument("--agy", default="", help="agy 可执行文件路径（默认自动查找）")
    args = ap.parse_args()
    if args.agy:
        _agy_bin = args.agy
    _cache_ttl_s = max(30, args.ttl)
    srv = ThreadingHTTPServer((args.host, args.port), Handler)
    print("listening on http://%s:%d/api/usage" % (args.host, args.port))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
