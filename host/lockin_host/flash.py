"""Safe STM32_Programmer_CLI wrapper enforcing board lock and hardware guardrails.

Guardrails (AGENTS.md §5):
  - Acquires OS-level exclusive .board-lock before invoking the programmer.
  - Always connects with `port=SWD mode=UR` (connect under reset) so firmware
    clock/SWD bugs cannot wedge the board.
  - Pins `sn=<serial>` when configured in .bench.local.toml or CLI args.
  - Unconditionally rejects option-byte writes (`-ob`), readout-protection
    changes (`rdp`, `-rdu`), mass erase (`-e all`), and ST-LINK firmware updates
    (`-u` / `--update`).
"""

from __future__ import annotations

import glob
from pathlib import Path
import shutil
import subprocess
from typing import Callable, Sequence

from .config import BenchConfig, find_repo_root, load_bench_config
from .lock import BoardLock


class FlashError(RuntimeError):
    """Raised when flashing fails or STM32_Programmer_CLI cannot be found."""


class FlashGuardrailError(FlashError):
    """Raised when a forbidden programmer flag is requested."""


_FORBIDDEN_TOKENS = frozenset({
    "-ob",
    "--optionbytes",
    "-rdu",
    "--readunprotect",
    "-u",
    "--update",
})


def validate_extra_args(extra_args: Sequence[str]) -> None:
    """Reject any dangerous STM32_Programmer_CLI arguments."""
    lowered = [a.strip().lower() for a in extra_args]
    for i, tok in enumerate(lowered):
        if tok in _FORBIDDEN_TOKENS:
            raise FlashGuardrailError(f"Forbidden STM32_Programmer_CLI flag: {extra_args[i]!r}")
        if "rdp" in tok:
            raise FlashGuardrailError(f"RDP modification is forbidden: {extra_args[i]!r}")
        if tok in ("-e", "--erase"):
            nxt = lowered[i + 1] if i + 1 < len(lowered) else ""
            if nxt in ("all", "[all]"):
                raise FlashGuardrailError("Mass erase ('-e all') is forbidden")
        if tok.startswith("-e=") or tok.startswith("--erase="):
            val = tok.split("=", 1)[1]
            if "all" in val:
                raise FlashGuardrailError("Mass erase is forbidden")


def find_programmer_cli(explicit_path: str = "", config: BenchConfig | None = None) -> Path:
    """Locate STM32_Programmer_CLI from explicit path, config, PATH, or CubeIDE."""
    candidates: list[str] = []
    if explicit_path:
        candidates.append(explicit_path)
    if config and config.stm32_programmer_cli:
        candidates.append(config.stm32_programmer_cli)

    for c in candidates:
        p = Path(c)
        if p.is_file():
            return p

    on_path = shutil.which("STM32_Programmer_CLI")
    if on_path:
        return Path(on_path)

    patterns = [
        "C:/ST/STM32CubeIDE_*/STM32CubeIDE/plugins/*cubeprogrammer*/tools/bin/STM32_Programmer_CLI.exe",
        "/opt/st/stm32cubeide_*/plugins/*cubeprogrammer*/tools/bin/STM32_Programmer_CLI",
    ]
    for pat in patterns:
        matches = sorted(glob.glob(pat))
        if matches:
            return Path(matches[-1])

    raise FlashError(
        "STM32_Programmer_CLI not found on PATH, in .bench.local.toml, or under C:/ST/STM32CubeIDE_*"
    )


def build_flash_command(
    cli: Path,
    elf_path: Path,
    serial_number: str = "",
    extra_args: Sequence[str] = (),
) -> list[str]:
    """Construct the safe STM32_Programmer_CLI command line."""
    validate_extra_args(extra_args)
    cmd = [str(cli), "-c", "port=SWD", "mode=UR"]
    if serial_number.strip():
        cmd.append(f"sn={serial_number.strip()}")
    cmd.extend(["-w", str(elf_path), "-v", "-rst"])
    cmd.extend(extra_args)
    return cmd


def flash_firmware(
    elf_path: Path | None = None,
    serial_number: str = "",
    cli_path: str = "",
    extra_args: Sequence[str] = (),
    config: BenchConfig | None = None,
    lock_path: Path | None = None,
    dry_run: bool = False,
    runner: Callable[[list[str]], subprocess.CompletedProcess[str]] | None = None,
) -> list[str]:
    """Flash the Nucleo under OS board lock and return the executed command."""
    cfg = config if config is not None else load_bench_config()
    target_elf = (
        elf_path
        if elf_path is not None
        else find_repo_root() / "firmware" / "build" / "target" / "lockin.elf"
    )
    if not dry_run and not target_elf.is_file():
        raise FlashError(f"Firmware image not found: {target_elf}")

    cli = find_programmer_cli(explicit_path=cli_path, config=cfg)
    sn = serial_number or cfg.stlink_serial
    cmd = build_flash_command(cli=cli, elf_path=target_elf, serial_number=sn, extra_args=extra_args)

    if dry_run:
        return cmd

    exec_fn = runner or (lambda c: subprocess.run(c, check=False, text=True))
    with BoardLock(lock_path=lock_path, owner="lockin_host.flash"):
        proc = exec_fn(cmd)
        if proc.returncode != 0:
            raise FlashError(f"STM32_Programmer_CLI failed with exit code {proc.returncode}")
    return cmd
