#!/usr/bin/env python3
"""Notification hook: ping the user's phone when Claude Code is waiting on them.

Fallback for AGENTS.md §6: covers permission prompts and idle waits, where the
agent can't run `lockin_host notify` itself. Uses the webhook in .bench.local.toml.
Best-effort: always exits 0 so it never disturbs the session.
"""

from __future__ import annotations

import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host"))


def main() -> int:
    try:
        payload = json.load(sys.stdin)
    except Exception:
        payload = {}
    message = str(payload.get("message") or "Claude Code is waiting for you.")
    kind = str(payload.get("notification_type") or "")
    title = "BLOCKED: permission" if "permission" in kind else "BLOCKED: waiting for input"
    try:
        from lockin_host.config import load_bench_config
        from lockin_host.notify import send_notification

        cfg = load_bench_config(ROOT / ".bench.local.toml")
        send_notification(title, message, webhook_url=cfg.notify_webhook_url)
    except Exception as exc:  # never break the session over a notification
        print(f"notify hook failed: {exc}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
