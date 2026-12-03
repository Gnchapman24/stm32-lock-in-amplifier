"""Unit tests for the M5 Claude Code PreToolUse guardrail hook."""

from __future__ import annotations

import importlib.util
from pathlib import Path
import pytest


def _load_guardrail():
    hook_path = Path(__file__).resolve().parents[2] / ".claude" / "hooks" / "guardrail.py"
    spec = importlib.util.spec_from_file_location("mfbt_guardrail", hook_path)
    assert spec is not None and spec.loader is not None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


guardrail = _load_guardrail()


@pytest.mark.parametrize(
    "cmd",
    [
        "STM32_Programmer_CLI -c port=SWD -ob RDP=0xCC",
        "STM32_Programmer_CLI.exe -c port=SWD --optionbytes BOR_LEV=0",
        "STM32_Programmer_CLI -c port=SWD -e all",
        "STM32_Programmer_CLI -c port=SWD --erase=all",
        "STM32_Programmer_CLI -c port=SWD -rdu",
        "STM32_Programmer_CLI -u",
        "git push --force origin mfbt-topic",
        "git push -f origin mfbt-topic",
        "git push origin main",
        "git push origin mfbt:main",
        "git tag -d pre-mfbt",
        "git tag -f pre-mfbt HEAD",
        "gh pr merge 10 --merge",
    ],
)
def test_dangerous_commands_blocked(cmd: str) -> None:
    reason = guardrail.evaluate_hook_payload(
        {"tool_name": "Bash", "tool_input": {"command": cmd}}
    )
    assert reason is not None


@pytest.mark.parametrize(
    "cmd",
    [
        "cmake --build --preset target",
        "python -m lockin_host cmd clock --json",
        "python -m lockin_host flash",
        "STM32_Programmer_CLI -c port=SWD mode=UR -w lockin.elf -v -rst",
        "git push -u origin mfbt-m5-guardrails",
        "gh pr create --base mfbt --head mfbt-m5-guardrails",
    ],
)
def test_safe_commands_allowed(cmd: str) -> None:
    reason = guardrail.evaluate_hook_payload(
        {"tool_name": "Bash", "tool_input": {"command": cmd}}
    )
    assert reason is None


def test_file_write_scope(tmp_path: Path) -> None:
    repo = tmp_path / "stm32-lock-in-amplifier"
    planning = tmp_path / "stm32-lock-in-amplifier-planning"
    outside = tmp_path / "other-project"
    repo.mkdir()
    planning.mkdir()
    outside.mkdir()

    assert (
        guardrail.evaluate_hook_payload(
            {"tool_name": "Write", "tool_input": {"file_path": str(repo / "firmware" / "a.c")}},
            repo_root=repo,
        )
        is None
    )
    assert (
        guardrail.evaluate_hook_payload(
            {"tool_name": "Edit", "tool_input": {"file_path": str(planning / "09-phase1-progress.md")}},
            repo_root=repo,
        )
        is None
    )
    assert (
        guardrail.evaluate_hook_payload(
            {"tool_name": "Write", "tool_input": {"file_path": str(outside / "secret.txt")}},
            repo_root=repo,
        )
        is not None
    )
