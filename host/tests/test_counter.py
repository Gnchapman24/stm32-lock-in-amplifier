"""Fake-serial unit tests for the Arduino UNO frequency counter reader."""

from __future__ import annotations

from collections import deque
import pytest

from lockin_host.counter import (
    CounterTimeoutError,
    parse_counter_line,
    read_frequency_from_serial,
)


class FakeCounterSerial:
    def __init__(self, rx_lines: list[bytes]) -> None:
        self.timeout: float | None = 0.05
        self._rx: deque[bytes] = deque(rx_lines)

    def write(self, data: bytes) -> int:
        return len(data)

    def flush(self) -> None:
        pass

    def readline(self) -> bytes:
        return self._rx.popleft() if self._rx else b""

    def reset_input_buffer(self) -> None:
        pass

    def close(self) -> None:
        pass


def test_parse_counter_line() -> None:
    assert parse_counter_line("freq counter ready: input on D5") is None
    r = parse_counter_line("edges=100092  f_raw=100092.0 Hz  f_cal=100000.2 Hz")
    assert r is not None
    assert r.edges == 100092
    assert r.f_raw_hz == pytest.approx(100092.0)
    assert r.f_cal_hz == pytest.approx(100000.2)

    r_legacy = parse_counter_line("edges=100092  f=100092.0 Hz")
    assert r_legacy is not None
    assert r_legacy.edges == 100092
    assert r_legacy.f_raw_hz == pytest.approx(100092.0)
    assert r_legacy.f_cal_hz == pytest.approx(100092.0)


def test_read_frequency_skips_banner_and_noise() -> None:
    ser = FakeCounterSerial([
        b"freq counter ready: input on D5\r\n",
        b"garbage partial\r\n",
        b"edges=100092  f_raw=100092.0 Hz  f_cal=100000.2 Hz\r\n",
        b"edges=100091  f_raw=100091.0 Hz  f_cal=99999.2 Hz\r\n",
    ])
    readings = read_frequency_from_serial(ser, timeout=0.5, samples=2)
    assert len(readings) == 2
    assert readings[0].f_cal_hz == pytest.approx(100000.2)
    assert readings[1].f_cal_hz == pytest.approx(99999.2)


def test_read_frequency_discards_stale_first_gate() -> None:
    ser = FakeCounterSerial([
        b"edges=0  f_raw=0.0 Hz  f_cal=0.0 Hz\r\n",
        b"edges=100091  f_raw=100090.6 Hz  f_cal=99998.8 Hz\r\n",
    ])
    readings = read_frequency_from_serial(ser, timeout=0.5, samples=1, discard=1)
    assert len(readings) == 1
    assert readings[0].f_cal_hz == pytest.approx(99998.8)


def test_read_frequency_times_out() -> None:
    ser = FakeCounterSerial([b"freq counter ready: input on D5\r\n"])
    with pytest.raises(CounterTimeoutError):
        read_frequency_from_serial(ser, timeout=0.05, samples=1)
