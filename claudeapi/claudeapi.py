#!/usr/bin/env python3
"""Claude 订阅用量（剩余额度）监控接口，无需鉴权，仅依赖标准库。

数据源：Anthropic OAuth usage 接口（Claude Code 同款）
    GET https://api.anthropic.com/api/oauth/usage

OAuth token 查找顺序：
    1. 环境变量 CLAUDE_OAUTH_TOKEN
    2. macOS 钥匙串 "Claude Code-credentials"
    3. ~/.claude/.credentials.json（Linux / 旧版）

运行：
    python3 claudeapi.py [--host 0.0.0.0] [--port 8787]

接口：
    GET /api/usage   返回 JSON（见下）
    GET /healthz     返回 ok

返回示例（对应界面"剩余用量"页）：
    {
      "ok": true,
      "stale": false,
      "updated_at": 1793329800,
      "now": 1793329812,
      "five_hour": {            // "5 小时"卡片 + "5 小时额度重置"
        "remaining_pct": 0,     // 剩余 62%
        "used_pct": 100,        // 已用 38%
        "resets_at": 1793329860,   // Unix 秒，0 表示缺失
        "resets_in_s": 7860,       // 距重置秒数（按 now 计算）
        "reset_hhmm": "11:11",     // 本地时间 HH:MM
        "reset_date": "10月30日 11:11"
      },
      "seven_day": { ... }      // "1 周"卡片 + "每周额度重置"
    }
"""
import argparse
import json
import os
import re
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

USAGE_URL = "https://api.anthropic.com/api/oauth/usage"
CACHE_TTL_S = 60  # usage 接口有频控，缓存期内直接复用
HTTP_TIMEOUT_S = 10

_lock = threading.Lock()
_cache = {"at": 0.0, "data": None}


def _read_token():
    tok = os.environ.get("CLAUDE_OAUTH_TOKEN", "").strip()
    if tok:
        return tok
    raw = None
    if sys.platform == "darwin":
        try:
            raw = subprocess.check_output(
                ["security", "find-generic-password", "-s", "Claude Code-credentials", "-w"],
                stderr=subprocess.DEVNULL, timeout=5).decode().strip()
        except Exception:
            raw = None
    if not raw:
        path = os.path.expanduser("~/.claude/.credentials.json")
        try:
            with open(path, encoding="utf-8") as f:
                raw = f.read()
        except OSError:
            raw = None
    if not raw:
        raise RuntimeError("找不到 Claude OAuth token（设置 CLAUDE_OAUTH_TOKEN 或先登录 Claude Code）")
    try:
        return json.loads(raw)["claudeAiOauth"]["accessToken"]
    except (ValueError, KeyError, TypeError):
        raise RuntimeError("凭据格式无法解析")


def _fetch_usage():
    req = urllib.request.Request(USAGE_URL, headers={
        "Authorization": "Bearer " + _read_token(),
        "anthropic-beta": "oauth-2025-04-20",
        "Accept": "application/json",
        "User-Agent": "claude-code/2.0",
    })
    with urllib.request.urlopen(req, timeout=HTTP_TIMEOUT_S) as r:
        return json.load(r)


def _parse_iso(s):
    """ISO8601 → Unix 秒；失败返回 0。"""
    if not s:
        return 0
    try:
        s = re.sub(r"\.\d+", "", s.replace("Z", "+00:00"))  # py3.9 不认非 3/6 位小数
        return int(datetime.fromisoformat(s).timestamp())
    except ValueError:
        return 0


def _window(w, now):
    """把 {utilization, resets_at} 转成界面所需字段。"""
    if not isinstance(w, dict) or w.get("utilization") is None:
        return None
    used = max(0.0, min(100.0, float(w["utilization"])))
    reset = _parse_iso(w.get("resets_at"))
    out = {
        "remaining_pct": round(100 - used, 1),
        "used_pct": round(used, 1),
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
    return {
        "ok": True,
        "stale": stale,
        "updated_at": int(fetched_at),
        "now": now,
        "five_hour": _window(raw.get("five_hour"), now),
        "seven_day": _window(raw.get("seven_day"), now),
    }


def get_usage():
    with _lock:
        now = time.time()
        if _cache["data"] is not None and now - _cache["at"] < CACHE_TTL_S:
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
            except urllib.error.HTTPError as e:
                msg = "上游 HTTP %d" % e.code
            except Exception as e:
                msg = str(e)
            return self._send(502, json.dumps({"ok": False, "error": msg}, ensure_ascii=False))
        self._send(404, json.dumps({"ok": False, "error": "not found"}))

    def log_message(self, fmt, *args):
        sys.stderr.write("%s %s\n" % (datetime.now().strftime("%H:%M:%S"), fmt % args))


def main():
    ap = argparse.ArgumentParser(description="Claude 用量监控接口")
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("--port", type=int, default=8787)
    args = ap.parse_args()
    srv = ThreadingHTTPServer((args.host, args.port), Handler)
    print("listening on http://%s:%d/api/usage" % (args.host, args.port))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
