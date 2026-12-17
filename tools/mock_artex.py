#!/usr/bin/env python3
"""Minimal mock ARTEX backend used for VIGIL end-to-end tests (HTTP, port 8787)."""
import json
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

TOKEN = "tok123"
log = open("/tmp/mock_artex.log", "a", buffering=1)


def L(msg):
    log.write(f"{time.strftime('%H:%M:%S')} {msg}\n")


TASKS = {"tasks": [
    {"id": "t1", "name": "Acme Storefront", "description": "Pentest acme.test shop", "status": "running",
     "goals_total": 8, "goals_met": 5, "turbo": False,
     "findings": {"critical": 1, "high": 2, "medium": 2, "low": 1},
     "created_unix": 1797000000, "last_activity_unix": 1797000500},
    {"id": "t2", "name": "VPN Gateway", "description": "gateway audit", "status": "paused", "paused": True,
     "goals_total": 4, "goals_met": 1,
     "findings": {"critical": 0, "high": 0, "medium": 1, "low": 0}},
], "active": "t1"}

PENDING = {"pending": [
    {"id": 101, "task_id": "t1", "agent_name": "worker-1", "tool_name": "bash",
     "tool_input": {"command": "curl -s -X POST https://shop.acme.test/api/checkout -d '{\"coupon\":\"SAVE10\",\"qty\":-1}'"},
     "reason": "Outbound HTTP request to target with negative quantity payload",
     "risk": {"score": 78, "level": "high"}, "created_at": "2026-12-17T01:00:00Z"},
]}

FINDINGS = [
    {"id": "F-1", "name": "IDOR on /api/orders", "vulnclass": "idor", "severity": "critical",
     "status": "confirmed", "summary": "Order id enumeration leaks other users' data",
     "assets": [{"label": "shop.acme.test"}], "ts": "2026-12-17T00:55:00Z"},
    {"id": "F-2", "name": "Reflected XSS in search", "vulnclass": "xss", "severity": "high",
     "status": "triaged", "summary": "q parameter reflected unescaped",
     "assets": [{"label": "www.acme.test"}], "ts": "2026-12-17T00:50:00Z"},
    {"id": "F-3", "name": "Missing HSTS", "vulnclass": "headers", "severity": "low",
     "status": "new", "summary": "Strict-Transport-Security missing",
     "assets": [{"label": "acme.test"}], "ts": "2026-12-17T00:40:00Z"},
]

ACTIVITY = [
    {"seq": 10, "worker": "worker-1", "ts": "2026-12-17T01:01:10Z", "kind": "tool",
     "summary": "Navigating to https://shop.acme.test/cart", "is_error": False},
    {"seq": 11, "worker": "worker-1", "ts": "2026-12-17T01:01:40Z", "kind": "finding",
     "summary": "Confirmed IDOR on /api/orders", "is_error": False},
]


class H(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        L("http " + fmt % args)

    def _send(self, code, obj):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)
        L(f"--> {self.command} {self.path} {code}")

    def _auth(self):
        if self.path.startswith("/api/auth/") or self.path.startswith("/api/health"):
            return True
        if self.headers.get("Authorization") != f"Bearer {TOKEN}":
            self._send(401, {"error": "unauthorized"})
            return False
        return True

    def _body(self):
        n = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(n) if n else b""
        try:
            return json.loads(raw or b"{}")
        except Exception:
            return {"_raw": raw.decode(errors="replace")}

    def handle_any(self):
        u = urlparse(self.path)
        p = u.path
        q = parse_qs(u.query)
        if p == "/api/auth/status":
            return self._send(200, {"initialized": True})
        if p == "/api/health":
            return self._send(200, {"ok": True, "version": "0.9.1-mock", "isolation": {"mode": "sandbox"}})
        if p == "/api/auth/login" and self.command == "POST":
            b = self._body()
            if b.get("username") == "admin" and b.get("password") == "secret":
                return self._send(200, {"token": TOKEN})
            return self._send(401, {"error": "bad credentials"})
        if not self._auth():
            return
        if p == "/api/tasks" and self.command == "GET":
            return self._send(200, TASKS)
        if p == "/api/intercept/pending" and self.command == "GET":
            return self._send(200, PENDING)
        if p.startswith("/api/intercept/pending/") and p.endswith("/decide") and self.command == "POST":
            b = self._body()
            L(f"decide body={b}")
            pid = int(p.split("/")[4])
            if PENDING["pending"] and PENDING["pending"][0]["id"] == pid:
                PENDING["pending"].pop(0)
            return self._send(200, {"ok": b.get("decision") in ("allowed", "denied")})
        if p.startswith("/api/intercept/pending/") and p.endswith("/always-allow") and self.command == "POST":
            pid = int(p.split("/")[4])
            if PENDING["pending"] and PENDING["pending"][0]["id"] == pid:
                PENDING["pending"].pop(0)
            return self._send(200, {"rule": {"id": 1}, "created": True})
        if p.startswith("/api/tasks/") and p.endswith("/coverage"):
            return self._send(200, {"enabled": True, "tested": 16, "denominator": 25, "pct": 64, "gaps": [1, 2, 3, 4]})
        if p == "/api/exploration/activity":
            items = ACTIVITY
            since = q.get("since")
            if since:
                items = [a for a in ACTIVITY if a["seq"] > int(since[0])]
            return self._send(200, {"items": items, "cursor": 11})
        if p == "/api/exploration/findings/stats":
            return self._send(200, {"total": 6, "critical": 1, "high": 2, "medium": 2, "low": 1})
        if p == "/api/exploration/findings":
            return self._send(200, FINDINGS)
        if p.startswith("/api/exploration/findings/") and p.endswith("/retests") and self.command == "POST":
            return self._send(201, {"retest": {"id": "r1"}, "created": True})
        if p == "/api/target-gate/posture":
            return self._send(200, {"ungated_unfinished_tasks": 0, "gated_unfinished_tasks": 2})
        if p.startswith("/api/tasks/") and p.endswith("/control") and self.command == "POST":
            b = self._body()
            L(f"control body={b}")
            return self._send(200, {"id": p.split("/")[3], "paused": b.get("action") == "pause", "queued": False, "status": "paused"})
        if p.startswith("/api/tasks/") and p.endswith("/extend") and self.command == "POST":
            b = self._body()
            L(f"extend body={b}")
            return self._send(200, {"id": p.split("/")[3], "ok": True})
        if p.startswith("/api/tasks/") and p.count("/") == 3 and self.command == "PATCH":
            b = self._body()
            L(f"patch body={b}")
            if b.get("turbo") is True:
                TASKS["tasks"][0]["turbo"] = True
            return self._send(200, TASKS["tasks"][0])
        if p == "/api/chat" and self.command == "POST":
            b = self._body()
            L(f"chat body={b}")
            return self._send(200, {"reply": "mock reply", "mode": "mock"})
        return self._send(404, {"error": "not found", "path": p})

    do_GET = handle_any
    do_POST = handle_any
    do_PATCH = handle_any
    do_PUT = handle_any
    do_DELETE = handle_any


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8787
    ThreadingHTTPServer(("127.0.0.1", port), H).serve_forever()