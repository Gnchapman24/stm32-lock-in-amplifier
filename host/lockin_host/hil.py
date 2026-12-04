"""One-command hardware-in-the-loop runner (M3): build -> flash -> test -> report."""

from __future__ import annotations

from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path
import subprocess
import sys
import time

from .config import find_repo_root, load_bench_config
from .console import HostConsole, redact_idn_uid
from .flash import flash_firmware
from .lock import BoardLock
from .ports import find_stlink_port


@dataclass(frozen=True)
class HilResult:
    passed: bool
    pytest_returncode: int
    pytest_output: str
    report_path: Path
    snapshots: dict[str, list[str]]


def format_hil_report(
    *,
    timestamp_utc: str,
    git_rev: str,
    passed: bool,
    built: bool,
    flashed: bool,
    snapshots: dict[str, list[str]],
    pytest_output: str,
) -> str:
    """Format a concise markdown HIL report with MCU UID redacted."""
    status = "PASS" if passed else "FAIL"
    lines: list[str] = [
        f"# HIL Verification Report — {timestamp_utc}",
        "",
        f"- **Result:** {status}",
        f"- **Git revision:** `{git_rev}`",
        f"- **Build step:** {'ran' if built else 'skipped'}",
        f"- **Flash step:** {'ran (SWD mode=UR)' if flashed else 'skipped'}",
        "",
        "## Board Read-Back (UID redacted)",
        "",
    ]

    for cmd, reply in snapshots.items():
        lines.append(f"### `{cmd}`")
        lines.append("```text")
        for r in reply:
            lines.append(redact_idn_uid(r))
        lines.append("```")
        lines.append("")

    lines.extend([
        "## Pytest (`--hw`) Output",
        "",
        "```text",
        redact_idn_uid(pytest_output.strip()),
        "```",
        "",
    ])
    return "\n".join(lines)


def _git_describe(repo_root: Path) -> str:
    proc = subprocess.run(
        ["git", "describe", "--always", "--dirty", "--tags"],
        cwd=repo_root,
        capture_output=True,
        text=True,
        check=False,
    )
    return proc.stdout.strip() if proc.returncode == 0 and proc.stdout.strip() else "unknown"


def _collect_snapshots(timeout: float = 2.0) -> dict[str, list[str]]:
    cfg = load_bench_config()
    port = find_stlink_port(
        serial_number=cfg.stlink_serial,
        explicit_port=cfg.stlink_port,
    )
    cmds = ["*IDN?", "clock", "fault", "cordic", "dac check", "adc check"]
    out: dict[str, list[str]] = {}
    with BoardLock(owner="lockin_host.hil"):
        with HostConsole.open(port=port, baud=cfg.stlink_baud, timeout=timeout) as con:
            con.command("sample stop", timeout=timeout)
            for c in cmds:
                out[c] = con.command(c, timeout=timeout)
    return out


def run_hil(
    *,
    phase: int = 1,
    skip_build: bool = False,
    skip_flash: bool = False,
    require_counter: bool = False,
    reboot_wait_s: float = 1.0,
    report_path: Path | None = None,
) -> HilResult:
    """Run build -> flash -> reboot -> pytest --hw and write a markdown report."""
    repo_root = find_repo_root()
    fw_dir = repo_root / "firmware"
    host_dir = repo_root / "host"

    if not skip_build:
        for cmd in (
            ["cmake", "--preset", "target"],
            ["cmake", "--build", "--preset", "target"],
        ):
            proc = subprocess.run(cmd, cwd=fw_dir, check=False)
            if proc.returncode != 0:
                raise RuntimeError(f"Firmware build failed: {' '.join(cmd)}")

    if not skip_flash:
        flash_firmware()
        if reboot_wait_s > 0:
            time.sleep(reboot_wait_s)

    pytest_cmd = [sys.executable, "-m", "pytest", "-v", "-s", "--no-header", "--hw", "tests/hw"]
    if require_counter:
        pytest_cmd.append("--require-counter")
    proc = subprocess.run(
        pytest_cmd,
        cwd=host_dir,
        capture_output=True,
        text=True,
        check=False,
    )
    pytest_output = (proc.stdout or "") + ("\n" + proc.stderr if proc.stderr else "")
    passed = proc.returncode == 0

    try:
        snapshots = _collect_snapshots()
    except Exception as exc:
        snapshots = {"error": [f"Could not collect board snapshots: {exc}"]}

    now = datetime.now(timezone.utc)
    date_str = now.strftime("%Y-%m-%d")
    ts_str = now.strftime("%Y-%m-%d %H:%M:%SZ")
    out_path = (
        report_path
        if report_path is not None
        else repo_root / "results" / f"phase{phase}" / "hil" / f"{date_str}.md"
    )
    out_path.parent.mkdir(parents=True, exist_ok=True)
    report_md = format_hil_report(
        timestamp_utc=ts_str,
        git_rev=_git_describe(repo_root),
        passed=passed,
        built=not skip_build,
        flashed=not skip_flash,
        snapshots=snapshots,
        pytest_output=pytest_output,
    )
    out_path.write_text(report_md, encoding="utf-8")

    return HilResult(
        passed=passed,
        pytest_returncode=proc.returncode,
        pytest_output=pytest_output,
        report_path=out_path,
        snapshots=snapshots,
    )
