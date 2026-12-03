"""Reader for the Arduino UNO frequency counter (tools/freq_counter/freq_counter.ino)."""

from __future__ import annotations

from dataclasses import dataclass
import re
import time

from .console import SerialLike


_READING_CAL_RE = re.compile(
    r"edges=(\d+)\s+f_raw=([0-9]+(?:\.[0-9]+)?)\s+Hz\s+f_cal=([0-9]+(?:\.[0-9]+)?)\s+Hz"
)
_READING_LEGACY_RE = re.compile(
    r"edges=(\d+)\s+f=([0-9]+(?:\.[0-9]+)?)\s+Hz"
)


class CounterError(RuntimeError):
    """Base error for Arduino frequency-counter communication."""


class CounterTimeoutError(CounterError):
    """Raised when no valid reading arrives within the timeout."""


@dataclass(frozen=True)
class CounterReading:
    edges: int
    f_raw_hz: float
    f_cal_hz: float
    raw_line: str


def parse_counter_line(line: str) -> CounterReading | None:
    """Parse one line from freq_counter.ino; return None for banners or noise."""
    m = _READING_CAL_RE.search(line)
    if m:
        return CounterReading(
            edges=int(m.group(1)),
            f_raw_hz=float(m.group(2)),
            f_cal_hz=float(m.group(3)),
            raw_line=line.strip(),
        )
    m = _READING_LEGACY_RE.search(line)
    if m:
        f_hz = float(m.group(2))
        return CounterReading(
            edges=int(m.group(1)),
            f_raw_hz=f_hz,
            f_cal_hz=f_hz,
            raw_line=line.strip(),
        )
    return None


def read_frequency_from_serial(
    ser: SerialLike,
    timeout: float = 5.0,
    samples: int = 1,
    discard: int = 0,
    min_elapsed_s: float = 0.0,
) -> list[CounterReading]:
    """Read `samples` calibrated frequency lines from an open SerialLike port.

    Opening an Arduino UNO on Windows pulses DTR and resets the MCU (~1.5 s
    bootloader + 1 s measurement gate), so default timeout is 5.0 s and boot
    banner lines are skipped automatically. Set `discard=1` or `min_elapsed_s=1.1`
    after changing the measured signal so any stale or partial gate is ignored.
    """
    if samples < 1:
        raise ValueError("samples must be >= 1")
    if discard < 0:
        raise ValueError("discard must be >= 0")

    t_start = time.monotonic()
    deadline = t_start + timeout
    readings: list[CounterReading] = []
    discarded = 0

    while time.monotonic() < deadline and len(readings) < samples:
        raw = ser.readline()
        if not raw:
            continue
        line = raw.decode("utf-8", errors="replace").strip()
        parsed = parse_counter_line(line)
        if parsed is not None:
            if (time.monotonic() - t_start) < min_elapsed_s:
                continue
            if discarded < discard:
                discarded += 1
                continue
            readings.append(parsed)

    if len(readings) < samples:
        raise CounterTimeoutError(
            f"Timed out after {timeout:.2f}s waiting for {samples} counter reading(s) "
            f"(got {len(readings)})"
        )
    return readings


def read_frequency(
    port: str,
    baud: int = 115200,
    timeout: float = 5.0,
    samples: int = 1,
    discard: int = 0,
    min_elapsed_s: float = 0.0,
) -> list[CounterReading]:
    """Open the Arduino counter port and return calibrated frequency readings."""
    import serial

    ser = serial.Serial(
        port=port,
        baudrate=baud,
        timeout=min(0.25, timeout),
    )
    try:
        ser.reset_input_buffer()
        return read_frequency_from_serial(
            ser,
            timeout=timeout,
            samples=samples,
            discard=discard,
            min_elapsed_s=min_elapsed_s,
        )
    finally:
        ser.close()
