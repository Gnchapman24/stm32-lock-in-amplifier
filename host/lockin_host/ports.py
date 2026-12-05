"""Serial port discovery for ST-LINK VCP and Arduino UNO frequency counter."""

from __future__ import annotations

import sys
from dataclasses import dataclass
from typing import Iterable

STLINK_VID = 0x0483
# Official Arduino UNO (0x2341 / 0x2A03) and common CH340/CP2102/FTDI clones
ARDUINO_VIDS = frozenset({0x2341, 0x2A03, 0x1A86, 0x10C4, 0x0403})


@dataclass(frozen=True)
class PortInfo:
    device: str
    description: str
    vid: int | None
    pid: int | None
    serial_number: str | None


class PortNotFoundError(RuntimeError):
    """Raised when a matching serial port cannot be located."""


def list_serial_ports() -> list[PortInfo]:
    """Enumerate system serial ports via pyserial."""
    from serial.tools import list_ports

    result: list[PortInfo] = []
    for p in list_ports.comports():
        result.append(
            PortInfo(
                device=p.device,
                description=p.description or "",
                vid=p.vid,
                pid=p.pid,
                serial_number=p.serial_number,
            )
        )
    return result


def find_stlink_port(
    serial_number: str = "",
    explicit_port: str = "",
    ports: Iterable[PortInfo] | None = None,
) -> str:
    """Return the ST-LINK VCP device name, matching optional serial number."""
    if explicit_port:
        return explicit_port

    candidates = list(ports) if ports is not None else list_serial_ports()
    stlinks = [p for p in candidates if p.vid == STLINK_VID]

    if serial_number:
        want = serial_number.strip().upper()
        matched = [p for p in stlinks if (p.serial_number or "").strip().upper() == want]
        if len(matched) == 1:
            return matched[0].device
        if len(matched) > 1:
            raise PortNotFoundError(f"Multiple ST-LINK ports match serial {serial_number}")
        # Windows sometimes reports the VCP interface's device-instance ID instead of
        # the probe serial (seen after re-enumeration via USB hubs). With exactly one
        # ST-LINK attached the match is unambiguous, so fall back to it.
        if len(stlinks) == 1:
            print(
                f"warning: ST-LINK serial not reported by OS for {stlinks[0].device}; "
                "using the only ST-LINK attached",
                file=sys.stderr,
            )
            return stlinks[0].device
        raise PortNotFoundError(f"No ST-LINK port found with serial {serial_number}")

    if len(stlinks) == 1:
        return stlinks[0].device
    if len(stlinks) > 1:
        devs = ", ".join(p.device for p in stlinks)
        raise PortNotFoundError(
            f"Multiple ST-LINK ports found ({devs}); set [stlink].serial in .bench.local.toml"
        )
    raise PortNotFoundError("No ST-LINK VCP port found (VID 0x0483)")


def find_counter_port(
    serial_number: str = "",
    explicit_port: str = "",
    exclude_port: str = "",
    ports: Iterable[PortInfo] | None = None,
) -> str:
    """Return the Arduino UNO frequency-counter serial port."""
    if explicit_port:
        return explicit_port

    candidates = list(ports) if ports is not None else list_serial_ports()
    arduinos = [
        p
        for p in candidates
        if p.vid in ARDUINO_VIDS and p.device != exclude_port
    ]

    if serial_number:
        want = serial_number.strip().upper()
        matched = [p for p in arduinos if (p.serial_number or "").strip().upper() == want]
        if len(matched) == 1:
            return matched[0].device
        raise PortNotFoundError(f"No Arduino counter port found with serial {serial_number}")

    if len(arduinos) == 1:
        return arduinos[0].device
    if len(arduinos) > 1:
        devs = ", ".join(p.device for p in arduinos)
        raise PortNotFoundError(
            f"Multiple Arduino-like ports found ({devs}); set [counter].port in .bench.local.toml"
        )
    raise PortNotFoundError("No Arduino frequency counter port found")
