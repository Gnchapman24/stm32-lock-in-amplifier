"""Pytest configuration for hardware-in-the-loop (HIL) tests.

Tests marked `@pytest.mark.hw` are skipped automatically unless `--hw` is given,
so CI and plain `pytest` runs never touch physical hardware.
"""

from __future__ import annotations

from typing import Iterator
import pytest

from lockin_host.config import load_bench_config
from lockin_host.console import HostConsole
from lockin_host.lock import BoardLock
from lockin_host.ports import PortNotFoundError, find_counter_port, find_stlink_port


def pytest_addoption(parser: pytest.Parser) -> None:
    parser.addoption(
        "--hw",
        action="store_true",
        default=False,
        help="Run hardware-in-the-loop tests against a connected NUCLEO-G474RE",
    )
    parser.addoption(
        "--require-counter",
        action="store_true",
        default=False,
        help="Fail instead of skipping if the Arduino UNO frequency counter is not connected",
    )


def pytest_collection_modifyitems(
    config: pytest.Config, items: list[pytest.Item]
) -> None:
    if config.getoption("--hw"):
        return
    skip_hw = pytest.mark.skip(reason="need --hw option to run hardware tests")
    for item in items:
        if "hw" in item.keywords:
            item.add_marker(skip_hw)


@pytest.fixture(scope="session")
def hw_console() -> Iterator[HostConsole]:
    """Session-scoped host-mode console under OS-level .board-lock."""
    cfg = load_bench_config()
    port = find_stlink_port(
        serial_number=cfg.stlink_serial,
        explicit_port=cfg.stlink_port,
    )
    with BoardLock(owner="pytest.hw"):
        with HostConsole.open(port=port, baud=cfg.stlink_baud, timeout=3.0) as con:
            yield con


@pytest.fixture(scope="session")
def counter_port(request: pytest.FixtureRequest) -> str:
    """Return the Arduino UNO counter port, or skip unless --require-counter."""
    cfg = load_bench_config()
    try:
        return find_counter_port(
            serial_number=cfg.counter_serial,
            explicit_port=cfg.counter_port,
            exclude_port=cfg.stlink_port,
        )
    except PortNotFoundError as exc:
        if request.config.getoption("--require-counter"):
            pytest.fail(str(exc))
        pytest.skip(f"Arduino counter not connected: {exc}")
