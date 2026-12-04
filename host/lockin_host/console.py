"""Host-mode serial console client for the STM32 lock-in firmware (D34).

Protocol (firmware/src/app/telemetry.c):
  - 921600 8N1 on LPUART1 (ST-LINK VCP).
  - Sending Ctrl-U (0x15) + LF clears any half-typed stale input line.
  - Sending 'mode host\\n' disables echo/prompts/events/stream; every command
    reply thereafter ends with a '#END\\n' line.
  - If the firmware TX ring dropped any part of a reply, it emits '#TRUNC\\n'
    before '#END\\n'; we treat that as an explicit error.
"""

from __future__ import annotations

import re
import time
from typing import Protocol


HOST_END_MARKER = "#END"
HOST_TRUNC_MARKER = "#TRUNC"
CTRL_U = b"\x15"

_IDN_UID_RE = re.compile(
    r"(stm32-lock-in-amplifier,NUCLEO-G474RE,)([0-9A-Fa-f]{24})(,)"
)


class SerialLike(Protocol):
    """Minimal serial interface satisfied by pyserial.Serial and test fakes."""

    timeout: float | None

    def write(self, data: bytes) -> int | None: ...
    def flush(self) -> None: ...
    def readline(self) -> bytes: ...
    def read(self, size: int = 1) -> bytes: ...
    def reset_input_buffer(self) -> None: ...
    def close(self) -> None: ...


class ConsoleError(RuntimeError):
    """Base error for host-mode console communication."""


class ConsoleTimeoutError(ConsoleError):
    """Raised when '#END' is not received before the deadline."""


class ConsoleTruncatedError(ConsoleError):
    """Raised when the firmware reports '#TRUNC' (TX ring overflow)."""


def redact_idn_uid(text: str) -> str:
    """Replace the 96-bit MCU hardware UID in *IDN? output with <REDACTED>."""
    return _IDN_UID_RE.sub(r"\1<REDACTED>\3", text)


class HostConsole:
    """Framed host-mode command client over a SerialLike transport."""

    def __init__(self, ser: SerialLike, default_timeout: float = 2.0) -> None:
        self._ser = ser
        self.default_timeout = default_timeout
        self._in_host_mode = False

    @classmethod
    def open(
        cls,
        port: str,
        baud: int = 921600,
        timeout: float = 2.0,
    ) -> HostConsole:
        import serial

        ser = serial.Serial(
            port=port,
            baudrate=baud,
            bytesize=serial.EIGHTBITS,
            parity=serial.PARITY_NONE,
            stopbits=serial.STOPBITS_ONE,
            timeout=min(0.1, timeout),
        )
        if hasattr(ser, "set_buffer_size"):
            # Windows: room for a whole 32 KB capture frame in the driver buffer.
            ser.set_buffer_size(rx_size=65536)
        return cls(ser, default_timeout=timeout)

    def close(self) -> None:
        self._ser.close()

    def __enter__(self) -> HostConsole:
        self.enter_host_mode()
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.close()

    def enter_host_mode(self, timeout: float | None = None) -> None:
        """Clear any partial line, switch to host mode, and drain until '#END'."""
        wait = self.default_timeout if timeout is None else timeout
        self._ser.reset_input_buffer()
        # Ctrl-U clears any partial line in telemetry.c without echoing in host mode.
        self._ser.write(CTRL_U + b"mode host\n")
        self._ser.flush()
        self._read_until_end(wait, allow_pre_host_noise=True)
        self._in_host_mode = True

    def command(self, cmd: str, timeout: float | None = None) -> list[str]:
        """Send one command line and return its response lines (excluding '#END')."""
        if not self._in_host_mode:
            self.enter_host_mode(timeout=timeout)
        wait = self.default_timeout if timeout is None else timeout
        clean = cmd.strip()
        if "\n" in clean or "\r" in clean:
            raise ConsoleError("Command must be a single line")
        self._ser.write((clean + "\n").encode("ascii"))
        self._ser.flush()
        return self._read_until_end(wait, allow_pre_host_noise=False)

    def _read_until_end(self, timeout: float, allow_pre_host_noise: bool) -> list[str]:
        deadline = time.monotonic() + timeout
        lines: list[str] = []
        truncated = False

        while time.monotonic() < deadline:
            raw = self._ser.readline()
            if not raw:
                continue
            line = raw.decode("utf-8", errors="replace").rstrip("\r\n")
            if line == HOST_END_MARKER:
                if truncated and not allow_pre_host_noise:
                    raise ConsoleTruncatedError(
                        "Firmware reported #TRUNC (TX ring dropped part of reply)"
                    )
                return lines
            if line == HOST_TRUNC_MARKER:
                truncated = True
                continue
            lines.append(line)

        raise ConsoleTimeoutError(
            f"Timed out after {timeout:.2f}s waiting for {HOST_END_MARKER!r} "
            f"(received {len(lines)} line(s))"
        )
