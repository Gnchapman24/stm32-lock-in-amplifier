"""Host tooling for the STM32G474 lock-in amplifier (M1/M2)."""

from .config import BenchConfig, load_bench_config
from .console import (
    ConsoleError,
    ConsoleTimeoutError,
    ConsoleTruncatedError,
    HostConsole,
    redact_idn_uid,
)
from .counter import CounterError, CounterReading, CounterTimeoutError, read_frequency
from .flash import FlashError, FlashGuardrailError, flash_firmware
from .lock import BoardLock, BoardLockedError

__all__ = [
    "BenchConfig",
    "BoardLock",
    "BoardLockedError",
    "ConsoleError",
    "ConsoleTimeoutError",
    "ConsoleTruncatedError",
    "CounterError",
    "CounterReading",
    "CounterTimeoutError",
    "FlashError",
    "FlashGuardrailError",
    "HostConsole",
    "flash_firmware",
    "load_bench_config",
    "read_frequency",
    "redact_idn_uid",
]
