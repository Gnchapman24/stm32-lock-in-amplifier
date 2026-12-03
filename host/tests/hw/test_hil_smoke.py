"""Hardware-in-the-loop smoke tests for NUCLEO-G474RE (M3).

Run with:
    pytest -v --hw tests/hw
"""

from __future__ import annotations

import pytest

from lockin_host.console import HostConsole
from lockin_host.counter import read_frequency


pytestmark = pytest.mark.hw


def test_idn(hw_console: HostConsole) -> None:
    lines = hw_console.command("*IDN?")
    assert len(lines) == 1
    assert lines[0].startswith("stm32-lock-in-amplifier,NUCLEO-G474RE,")


def test_clock_170mhz_hse(hw_console: HostConsole) -> None:
    text = "\n".join(hw_console.command("clock"))
    assert "sysclk=170000000 Hz" in text
    assert "pll_source=HSE" in text
    assert "status=ok" in text
    assert "SWS=3" in text
    assert "LATENCY=4 WS" in text
    assert "R1MODE=0" in text


def test_fault_clean(hw_console: HostConsole) -> None:
    text = "\n".join(hw_console.command("fault"))
    assert "no fault recorded before the last reset" in text


def test_stats_zero_errors(hw_console: HostConsole) -> None:
    text = "\n".join(hw_console.command("stats"))
    assert "overrun=0 framing=0 noise=0 parity=0" in text
    assert "ring drops: rx=0 tx=0" in text
    assert "dropped_msgs=0 truncated=0" in text


def test_cordic_self_check(hw_console: HostConsole) -> None:
    hw_console.command("sample stop")
    text = "\n".join(hw_console.command("cordic"))
    assert "cordic PASS" in text


def test_dac_self_check(hw_console: HostConsole) -> None:
    hw_console.command("sample stop")
    text = "\n".join(hw_console.command("dac check"))
    assert "dac check PASS" in text
    assert "UDR=0" in text
    assert "TEIF2=0" in text


def test_sample_clock_via_counter(hw_console: HostConsole, counter_port: str) -> None:
    """Verify 100 kHz TIM2 sample clock on PB10 using the Arduino UNO counter."""
    hw_console.command("sample start")
    try:
        # Discard the first reading in case it straddled sample-start or came from a stale buffer.
        readings = read_frequency(port=counter_port, timeout=7.0, samples=1, discard=1)
        assert len(readings) == 1
        # Allow +-0.5% for UNO ceramic resonator temperature drift.
        assert 99500.0 <= readings[0].f_cal_hz <= 100500.0, readings[0].raw_line
    finally:
        hw_console.command("sample stop")
