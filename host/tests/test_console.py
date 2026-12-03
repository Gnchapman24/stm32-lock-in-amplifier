"""Fake-serial unit tests for the host-mode console framing protocol."""

from __future__ import annotations

from collections import deque
import pytest

from lockin_host.console import (
    CTRL_U,
    ConsoleError,
    ConsoleTimeoutError,
    ConsoleTruncatedError,
    HostConsole,
    redact_idn_uid,
)


class FakeSerial:
    def __init__(self, rx_lines: list[bytes]) -> None:
        self.timeout: float | None = 0.05
        self._rx: deque[bytes] = deque(rx_lines)
        self.written: list[bytes] = []
        self.reset_count = 0
        self.closed = False

    def write(self, data: bytes) -> int:
        self.written.append(data)
        return len(data)

    def flush(self) -> None:
        pass

    def readline(self) -> bytes:
        return self._rx.popleft() if self._rx else b""

    def reset_input_buffer(self) -> None:
        self.reset_count += 1

    def close(self) -> None:
        self.closed = True


def test_enter_host_mode_and_command() -> None:
    ser = FakeSerial([
        b"mode host\r\n",
        b"#END\n",
        b"sysclk=170000000 Hz  requested=HSE  pll_source=HSE  status=ok\n",
        b"RCC_CFGR=0x0000000F (SWS=3)  RCC_PLLCFGR=0x01005523\n",
        b"#END\n",
    ])
    with HostConsole(ser, default_timeout=0.5) as con:
        lines = con.command("clock")

    assert ser.reset_count == 1
    assert ser.written[0] == CTRL_U + b"mode host\n"
    assert ser.written[1] == b"clock\n"
    assert len(lines) == 2
    assert "sysclk=170000000 Hz" in lines[0]
    assert ser.closed


def test_truncated_reply_raises() -> None:
    ser = FakeSerial([
        b"mode host\n",
        b"#END\n",
        b"partial line\n",
        b"#TRUNC\n",
        b"#END\n",
    ])
    con = HostConsole(ser, default_timeout=0.5)
    with pytest.raises(ConsoleTruncatedError):
        con.command("help")


def test_missing_end_marker_times_out() -> None:
    ser = FakeSerial([b"mode host\n", b"#END\n", b"still waiting...\n"])
    con = HostConsole(ser, default_timeout=0.05)
    with pytest.raises(ConsoleTimeoutError):
        con.command("status", timeout=0.05)


def test_multiline_command_rejected() -> None:
    ser = FakeSerial([b"mode host\n", b"#END\n"])
    con = HostConsole(ser, default_timeout=0.5)
    with pytest.raises(ConsoleError):
        con.command("clock\nfault")


def test_redact_idn_uid() -> None:
    raw = "stm32-lock-in-amplifier,NUCLEO-G474RE,00112233445566778899AABB,pre-mfbt"
    redacted = redact_idn_uid(raw)
    assert redacted == "stm32-lock-in-amplifier,NUCLEO-G474RE,<REDACTED>,pre-mfbt"
    assert "00112233" not in redacted
