"""Hardware-free unit tests for M3 HIL report formatting and UID redaction."""

from __future__ import annotations

from lockin_host.hil import format_hil_report


def test_format_hil_report_redacts_uid() -> None:
    report = format_hil_report(
        timestamp_utc="2026-12-02 22:00:00Z",
        git_rev="mfbt-test",
        passed=True,
        built=True,
        flashed=True,
        snapshots={
            "*IDN?": [
                "stm32-lock-in-amplifier,NUCLEO-G474RE,00112233445566778899AABB,mfbt-test"
            ],
            "clock": ["sysclk=170000000 Hz  status=ok"],
        },
        pytest_output="6 passed in 1.23s",
    )
    assert "**Result:** PASS" in report
    assert "00112233445566778899AABB" not in report
    assert "<REDACTED>" in report
    assert "sysclk=170000000 Hz" in report
    assert "6 passed in 1.23s" in report
