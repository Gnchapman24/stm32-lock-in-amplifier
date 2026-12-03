#!/usr/bin/env python3
"""PreToolUse guardrail hook for Claude Code (M5, AGENTS.md §§2, 5, 8).

Reads a JSON hook payload from stdin. Exits 0 to allow, or exits 2 with a
message on stderr to block:
  - Dangerous STM32_Programmer_CLI flags (-ob, --optionbytes, -e all, -rdu, rdp, -u)
  - Destructive git commands (force push, push to main, deleting/moving tags,
    merging PRs, touching pre-mfbt)
  - File edits/writes outside the two Lock-In project folders
"""

from __future__ import annotations

import json
from pathlib import Path
import re
import sys


_DANGEROUS_PROGRAMMER_RE = re.compile(
    r"stm32_programmer_cli.*?(?:"
    r"(?:^|\s)-ob(?:\s|$)|"
    r"--optionbytes|"
    r"(?:^|\s)(?:-e|--erase)(?:\s+|=)\[?all\]?(?:\s|$)|"
    r"(?:^|\s)-rdu(?:\s|$)|"
    r"\brdp\b|"
    r"(?:^|\s)(?:-u|--update)(?:\s|$)"
    r")",
    re.IGNORECASE,
)

_DANGEROUS_GIT_PATTERNS: list[tuple[re.Pattern[str], str]] = [
    (
        re.compile(r"\bgit\b.*\bpush\b.*(?:--force(?:-with-lease)?|\s-f(?:\s|$))", re.IGNORECASE),
        "Force-pushing is forbidden (AGENTS.md §2).",
    ),
    (
        re.compile(r"\bgit\b.*\bpush\b.*\b(?:origin\s+)?(?:[\w./-]+:)?main(?:\s|$)", re.IGNORECASE),
        "Pushing directly to main is forbidden (AGENTS.md §2).",
    ),
    (
        re.compile(r"\bgit\b.*\btag\b.*(?:\s-[df](?:\s|$)|--delete|--force)", re.IGNORECASE),
        "Deleting or moving tags is forbidden (AGENTS.md §2).",
    ),
    (
        re.compile(r"\bgit\b.*\bpush\b.*--delete\b.*\bpre-mfbt\b|\bgit\b.*\bpush\b.*:refs/tags/pre-mfbt\b", re.IGNORECASE),
        "Deleting the pre-mfbt rollback tag is forbidden (AGENTS.md §2).",
    ),
    (
        re.compile(r"\bgh\b.*\bpr\b.*\bmerge\b", re.IGNORECASE),
        "Agents must never merge PRs themselves (AGENTS.md §2).",
    ),
]


def allowed_roots(repo_root: Path | None = None) -> tuple[Path, Path]:
    """Return the two allowed Lock-In project directories."""
    root = (repo_root or Path(__file__).resolve().parents[2]).resolve()
    planning = (root.parent / "stm32-lock-in-amplifier-planning").resolve()
    return (root, planning)


def _is_within(path: Path, parent: Path) -> bool:
    try:
        path.resolve().relative_to(parent.resolve())
        return True
    except ValueError:
        return False


def check_command(command: str) -> str | None:
    """Return a block reason if `command` violates MFBT guardrails, else None."""
    if _DANGEROUS_PROGRAMMER_RE.search(command):
        return (
            "Blocked dangerous STM32_Programmer_CLI flag "
            "(-ob / --optionbytes / -e all / -rdu / rdp / -u). "
            "Use `python -m lockin_host flash` instead (AGENTS.md §5)."
        )
    for pattern, reason in _DANGEROUS_GIT_PATTERNS:
        if pattern.search(command):
            return reason
    return None


def check_file_path(file_path: str, repo_root: Path | None = None) -> str | None:
    """Return a block reason if `file_path` is outside the two Lock-In folders."""
    if not file_path:
        return None
    target = Path(file_path)
    if not target.is_absolute():
        base = (repo_root or Path(__file__).resolve().parents[2]).resolve()
        target = (base / target).resolve()
    else:
        target = target.resolve()

    roots = allowed_roots(repo_root)
    if any(_is_within(target, r) for r in roots):
        return None
    return (
        f"Blocked write outside the two Lock-In project folders: {target} "
        f"(allowed: {roots[0]}, {roots[1]})"
    )


def evaluate_hook_payload(payload: dict, repo_root: Path | None = None) -> str | None:
    """Evaluate a Claude Code PreToolUse JSON payload; return block reason or None."""
    tool_name = str(payload.get("tool_name", ""))
    tool_input = payload.get("tool_input") or {}
    if not isinstance(tool_input, dict):
        return None

    if tool_name == "Bash":
        return check_command(str(tool_input.get("command", "")))

    if tool_name in {"Edit", "Write", "MultiEdit"}:
        path = str(tool_input.get("file_path") or tool_input.get("path") or "")
        return check_file_path(path, repo_root=repo_root)

    return None


def main() -> int:
    raw = sys.stdin.read().strip()
    if not raw:
        return 0
    try:
        payload = json.loads(raw)
    except json.JSONDecodeError:
        return 0

    reason = evaluate_hook_payload(payload)
    if reason:
        print(f"MFBT guardrail blocked tool call: {reason}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
