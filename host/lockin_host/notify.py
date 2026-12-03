"""Desktop and optional webhook notifications for MFBT hand-offs & HW-REQUESTs (M6)."""

from __future__ import annotations

from dataclasses import dataclass, field
import shutil
import subprocess
import sys
from typing import Callable
from urllib import request
from xml.sax.saxutils import escape as xml_escape


@dataclass(frozen=True)
class NotifyResult:
    desktop_sent: bool
    webhook_sent: bool
    errors: list[str] = field(default_factory=list)


def _windows_toast_script(title: str, message: str) -> str:
    t = xml_escape(title).replace("'", "''")
    m = xml_escape(message).replace("'", "''")
    return (
        "[Windows.UI.Notifications.ToastNotificationManager, Windows.UI.Notifications, ContentType = WindowsRuntime] | Out-Null; "
        "[Windows.Data.Xml.Dom.XmlDocument, Windows.Data.Xml.Dom.XmlDocument, ContentType = WindowsRuntime] | Out-Null; "
        f"$xml = '<toast><visual><binding template=\"ToastText02\"><text id=\"1\">{t}</text><text id=\"2\">{m}</text></binding></visual></toast>'; "
        "$doc = New-Object Windows.Data.Xml.Dom.XmlDocument; "
        "$doc.LoadXml($xml); "
        "$toast = New-Object Windows.UI.Notifications.ToastNotification $doc; "
        "[Windows.UI.Notifications.ToastNotificationManager]::CreateToastNotifier('STM32 Lock-In MFBT').Show($toast)"
    )


def _send_desktop(
    title: str,
    message: str,
    runner: Callable[[list[str]], subprocess.CompletedProcess[str]] | None = None,
) -> tuple[bool, str | None]:
    run = runner or (lambda cmd: subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=5))

    if sys.platform == "win32":
        cmd = ["powershell", "-NoProfile", "-Command", _windows_toast_script(title, message)]
    elif sys.platform == "darwin":
        esc_t = title.replace('"', '\\"')
        esc_m = message.replace('"', '\\"')
        cmd = ["osascript", "-e", f'display notification "{esc_m}" with title "{esc_t}"']
    else:
        if not shutil.which("notify-send"):
            return False, "notify-send not found on PATH"
        cmd = ["notify-send", title, message]

    try:
        proc = run(cmd)
        if proc.returncode == 0:
            return True, None
        err = (proc.stderr or proc.stdout or f"exit {proc.returncode}").strip()
        return False, f"desktop notification failed: {err}"
    except Exception as exc:
        return False, f"desktop notification error: {exc}"


def _send_webhook(
    url: str,
    title: str,
    message: str,
    post_fn: Callable[[str, bytes, dict[str, str]], int] | None = None,
) -> tuple[bool, str | None]:
    body = message.encode("utf-8")
    headers = {
        "Content-Type": "text/plain; charset=utf-8",
        "Title": title,
    }
    if post_fn is not None:
        try:
            code = post_fn(url, body, headers)
            return (200 <= code < 300), (None if 200 <= code < 300 else f"HTTP {code}")
        except Exception as exc:
            return False, f"webhook error: {exc}"

    req = request.Request(url, data=body, headers=headers, method="POST")
    try:
        with request.urlopen(req, timeout=5.0) as resp:
            code = getattr(resp, "status", 200)
            return (200 <= code < 300), (None if 200 <= code < 300 else f"HTTP {code}")
    except Exception as exc:
        return False, f"webhook error: {exc}"


def send_notification(
    title: str,
    message: str,
    *,
    webhook_url: str = "",
    desktop: bool = True,
    runner: Callable[[list[str]], subprocess.CompletedProcess[str]] | None = None,
    post_fn: Callable[[str, bytes, dict[str, str]], int] | None = None,
) -> NotifyResult:
    """Send a desktop toast and/or webhook notification (best-effort)."""
    errors: list[str] = []
    desktop_ok = False
    webhook_ok = False

    if desktop:
        desktop_ok, err = _send_desktop(title, message, runner=runner)
        if err:
            errors.append(err)

    if webhook_url.strip():
        webhook_ok, err = _send_webhook(webhook_url.strip(), title, message, post_fn=post_fn)
        if err:
            errors.append(err)

    return NotifyResult(desktop_sent=desktop_ok, webhook_sent=webhook_ok, errors=errors)
