"""Unit tests for the safe STM32_Programmer_CLI flash wrapper."""

from __future__ import annotations

from pathlib import Path
import subprocess
import pytest

from lockin_host.config import BenchConfig
from lockin_host.flash import (
    FlashGuardrailError,
    build_flash_command,
    flash_firmware,
    validate_extra_args,
)
from lockin_host.lock import BoardLock, BoardLockedError


@pytest.mark.parametrize(
    "bad_args",
    [
        ["-ob", "RDP=0xCC"],
        ["--optionbytes", "BOR_LEV=0"],
        ["-e", "all"],
        ["--erase", "all"],
        ["-e=all"],
        ["-rdu"],
        ["-u"],
        ["--update"],
    ],
)
def test_forbidden_flags_rejected(bad_args: list[str]) -> None:
    with pytest.raises(FlashGuardrailError):
        validate_extra_args(bad_args)


def test_build_flash_command_uses_connect_under_reset_and_serial() -> None:
    cmd = build_flash_command(
        cli=Path("STM32_Programmer_CLI"),
        elf_path=Path("lockin.elf"),
        serial_number="SN1234",
    )
    assert "-c" in cmd
    assert "port=SWD" in cmd
    assert "mode=UR" in cmd
    assert "sn=SN1234" in cmd
    assert "-v" in cmd
    assert "-rst" in cmd


def test_flash_firmware_acquires_board_lock(tmp_path: Path) -> None:
    fake_cli = tmp_path / "STM32_Programmer_CLI.exe"
    fake_cli.write_text("", encoding="utf-8")
    fake_elf = tmp_path / "lockin.elf"
    fake_elf.write_bytes(b"\x7fELF")
    lock_file = tmp_path / ".board-lock"

    seen: list[list[str]] = []

    def fake_runner(cmd: list[str]) -> subprocess.CompletedProcess[str]:
        # While flashing is running, another BoardLock must fail.
        with pytest.raises(BoardLockedError):
            with BoardLock(lock_path=lock_file, owner="intruder"):
                pass
        seen.append(cmd)
        return subprocess.CompletedProcess(cmd, 0)

    cfg = BenchConfig(stlink_serial="MYSTLINK", stm32_programmer_cli=str(fake_cli))
    cmd = flash_firmware(
        elf_path=fake_elf,
        config=cfg,
        lock_path=lock_file,
        runner=fake_runner,
    )
    assert len(seen) == 1
    assert "mode=UR" in cmd
    assert "sn=MYSTLINK" in cmd
