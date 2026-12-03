"""Unit tests for .bench.local.toml loading and serial port auto-detection."""

from __future__ import annotations

from pathlib import Path
import pytest

from lockin_host.config import BenchConfig, load_bench_config
from lockin_host.ports import (
    PortInfo,
    PortNotFoundError,
    STLINK_VID,
    find_counter_port,
    find_stlink_port,
)


def test_load_bench_config_defaults_when_missing(tmp_path: Path) -> None:
    cfg = load_bench_config(tmp_path / "does-not-exist.toml")
    assert cfg == BenchConfig()


def test_load_bench_config_reads_toml(tmp_path: Path) -> None:
    p = tmp_path / ".bench.local.toml"
    p.write_text(
        '[stlink]\nserial = "FAKE1234"\nbaud = 115200\n'
        '[counter]\nport = "COM9"\n'
        '[tools]\nstm32_programmer_cli = "C:/tool/STM32_Programmer_CLI.exe"\n',
        encoding="utf-8",
    )
    cfg = load_bench_config(p)
    assert cfg.stlink_serial == "FAKE1234"
    assert cfg.stlink_baud == 115200
    assert cfg.counter_port == "COM9"
    assert cfg.stm32_programmer_cli == "C:/tool/STM32_Programmer_CLI.exe"


def test_find_stlink_port_by_serial() -> None:
    ports = [
        PortInfo("COM3", "STLink Virtual COM Port", STLINK_VID, 0x374E, "AAA111"),
        PortInfo("COM4", "STLink Virtual COM Port", STLINK_VID, 0x374E, "BBB222"),
    ]
    assert find_stlink_port(serial_number="bbb222", ports=ports) == "COM4"
    with pytest.raises(PortNotFoundError):
        find_stlink_port(ports=ports)  # ambiguous without serial


def test_find_counter_port_excludes_stlink() -> None:
    ports = [
        PortInfo("COM3", "STLink Virtual COM Port", STLINK_VID, 0x374E, "AAA111"),
        PortInfo("COM5", "Arduino Uno", 0x2341, 0x0043, "UNO1"),
    ]
    assert find_counter_port(exclude_port="COM3", ports=ports) == "COM5"
