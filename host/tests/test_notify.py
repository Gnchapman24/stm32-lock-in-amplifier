"""Unit tests for M6 desktop/webhook notifier."""

from __future__ import annotations

import subprocess

from lockin_host.notify import send_notification


def test_send_notification_desktop_and_webhook() -> None:
    ran: list[list[str]] = []
    posted: list[tuple[str, bytes, dict[str, str]]] = []

    def fake_runner(cmd: list[str]) -> subprocess.CompletedProcess[str]:
        ran.append(cmd)
        return subprocess.CompletedProcess(cmd, 0)

    def fake_post(url: str, body: bytes, headers: dict[str, str]) -> int:
        posted.append((url, body, headers))
        return 200

    res = send_notification(
        "HW-REQUEST 2",
        "Connect oscilloscope probe to PA4",
        webhook_url="https://ntfy.example/topic",
        desktop=True,
        runner=fake_runner,
        post_fn=fake_post,
    )
    assert res.webhook_sent is True
    assert len(posted) == 1
    assert posted[0][0] == "https://ntfy.example/topic"
    assert posted[0][1] == b"Connect oscilloscope probe to PA4"
    assert posted[0][2]["Title"] == "HW-REQUEST 2"
    # On Linux CI without notify-send, desktop_sent may be False; on Win/Mac fake_runner succeeds.
    if ran:
        assert res.desktop_sent is True


def test_send_notification_webhook_only() -> None:
    def fake_post(url: str, body: bytes, headers: dict[str, str]) -> int:
        return 204

    res = send_notification(
        "MFBT Block Done",
        "PR #11 ready for review",
        webhook_url="https://ntfy.example/topic",
        desktop=False,
        post_fn=fake_post,
    )
    assert res.desktop_sent is False
    assert res.webhook_sent is True
    assert res.errors == []
