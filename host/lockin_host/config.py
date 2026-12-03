"""Load gitignored local bench configuration (.bench.local.toml)."""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path
import tomllib


DEFAULT_STLINK_BAUD = 921600
DEFAULT_COUNTER_BAUD = 115200


@dataclass(frozen=True)
class BenchConfig:
    stlink_serial: str = ""
    stlink_port: str = ""
    stlink_baud: int = DEFAULT_STLINK_BAUD
    counter_port: str = ""
    counter_serial: str = ""
    counter_baud: int = DEFAULT_COUNTER_BAUD
    stm32_programmer_cli: str = ""
    notify_webhook_url: str = ""


def find_repo_root(start: Path | None = None) -> Path:
    """Walk upward from start (or this file) to find the repo root."""
    cur = (start or Path(__file__)).resolve()
    if cur.is_file():
        cur = cur.parent
    for parent in (cur, *cur.parents):
        if (parent / ".git").exists() or (parent / "firmware" / "CMakeLists.txt").exists():
            return parent
    return Path.cwd()


def load_bench_config(path: Path | None = None) -> BenchConfig:
    """Load .bench.local.toml if present; return defaults if missing."""
    cfg_path = path if path is not None else find_repo_root() / ".bench.local.toml"
    if not cfg_path.exists():
        return BenchConfig()

    with cfg_path.open("rb") as f:
        data = tomllib.load(f)

    stlink = data.get("stlink", {})
    counter = data.get("counter", {})
    tools = data.get("tools", {})
    notify = data.get("notify", {})

    return BenchConfig(
        stlink_serial=str(stlink.get("serial", "")).strip(),
        stlink_port=str(stlink.get("port", "")).strip(),
        stlink_baud=int(stlink.get("baud", DEFAULT_STLINK_BAUD)),
        counter_port=str(counter.get("port", "")).strip(),
        counter_serial=str(counter.get("serial", "")).strip(),
        counter_baud=int(counter.get("baud", DEFAULT_COUNTER_BAUD)),
        stm32_programmer_cli=str(tools.get("stm32_programmer_cli", "")).strip(),
        notify_webhook_url=str(notify.get("webhook_url", "")).strip(),
    )
