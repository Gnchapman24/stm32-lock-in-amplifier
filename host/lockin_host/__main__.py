"""CLI entry point: `python -m lockin_host <cmd|freq|flash|ports>`."""

from __future__ import annotations

import argparse
from dataclasses import asdict
import json
from pathlib import Path
import sys

from .config import load_bench_config
from .capture import CaptureError, analyze_loopback, parse_frame, read_capture
from .console import ConsoleError, HostConsole, redact_idn_uid
from .counter import CounterError, read_frequency
from .flash import FlashError, flash_firmware
from .hil import run_hil
from .lock import BoardLock, BoardLockedError
from .notify import send_notification
from .ports import PortNotFoundError, find_counter_port, find_stlink_port, list_serial_ports


def _cmd_ports(args: argparse.Namespace) -> int:
    ports = list_serial_ports()
    if args.json:
        print(json.dumps([asdict(p) for p in ports], indent=2))
        return 0
    if not ports:
        print("No serial ports found.")
        return 0
    for p in ports:
        vid = f"0x{p.vid:04X}" if p.vid is not None else "----"
        pid = f"0x{p.pid:04X}" if p.pid is not None else "----"
        sn = p.serial_number or ""
        print(f"{p.device:8s}  {vid}:{pid}  sn={sn}  {p.description}")
    return 0


def _cmd_console(args: argparse.Namespace) -> int:
    cfg = load_bench_config()
    port = find_stlink_port(
        serial_number=args.serial or cfg.stlink_serial,
        explicit_port=args.port or cfg.stlink_port,
    )
    baud = args.baud or cfg.stlink_baud

    with BoardLock(owner="lockin_host.cmd"):
        with HostConsole.open(port=port, baud=baud, timeout=args.timeout) as con:
            lines = con.command(args.command, timeout=args.timeout)

    if args.redact_uid:
        lines = [redact_idn_uid(line) for line in lines]

    if args.json:
        print(json.dumps({"command": args.command, "port": port, "lines": lines}, indent=2))
    else:
        for line in lines:
            print(line)
    return 0


def _cmd_capture(args: argparse.Namespace) -> int:
    cfg = load_bench_config()
    port = find_stlink_port(
        serial_number=args.serial or cfg.stlink_serial,
        explicit_port=args.port or cfg.stlink_port,
    )
    with BoardLock(owner="lockin_host.capture"):
        with HostConsole.open(port=port, baud=args.baud or cfg.stlink_baud, timeout=args.timeout) as con:
            _, frame = read_capture(con, k=args.k, amp=args.amp, timeout=args.timeout)
    if args.out:
        Path(args.out).write_bytes(frame)
    cap = parse_frame(frame)
    m = analyze_loopback(cap)
    result = {
        "header": asdict(cap.header),
        "crc32": f"0x{cap.crc:08X}",
        "f_hz": m.f_hz,
        "k": m.k,
        "ch1": asdict(m.ch1),
        "ch2": asdict(m.ch2),
        "gain_ch1": m.gain_ch1,
        "delay_ch1_us": m.delay_ch1_us,
        "delay_ch2_us": m.delay_ch2_us,
        "skew_ns": m.skew_ns,
        "max_abs_diff": m.max_abs_diff,
    }
    print(json.dumps(result, indent=2))
    return 0


def _cmd_freq(args: argparse.Namespace) -> int:
    cfg = load_bench_config()
    port = find_counter_port(
        serial_number=args.serial or cfg.counter_serial,
        explicit_port=args.port or cfg.counter_port,
        exclude_port=cfg.stlink_port,
    )
    baud = args.baud or cfg.counter_baud
    readings = read_frequency(port=port, baud=baud, timeout=args.timeout, samples=args.samples)

    if args.json:
        payload = asdict(readings[0]) if args.samples == 1 else [asdict(r) for r in readings]
        print(json.dumps(payload, indent=2))
    else:
        for r in readings:
            print(f"edges={r.edges}  f_raw={r.f_raw_hz:.1f} Hz  f_cal={r.f_cal_hz:.1f} Hz")
    return 0


def _cmd_flash(args: argparse.Namespace) -> int:
    elf = Path(args.elf) if args.elf else None
    cmd = flash_firmware(
        elf_path=elf,
        serial_number=args.serial or "",
        cli_path=args.cli or "",
        dry_run=args.dry_run,
    )
    if args.json:
        print(json.dumps({"command": cmd, "dry_run": args.dry_run}, indent=2))
    elif args.dry_run:
        print(" ".join(cmd))
    return 0


def _cmd_hil(args: argparse.Namespace) -> int:
    res = run_hil(
        phase=args.phase,
        skip_build=args.no_build,
        skip_flash=args.no_flash,
        require_counter=args.require_counter,
        reboot_wait_s=args.reboot_wait,
        report_path=Path(args.report) if args.report else None,
    )
    if args.json:
        print(
            json.dumps(
                {
                    "passed": res.passed,
                    "pytest_returncode": res.pytest_returncode,
                    "report_path": str(res.report_path),
                },
                indent=2,
            )
        )
    else:
        print(res.pytest_output.strip())
        print(f"\nHIL report written to: {res.report_path}")
    return 0 if res.passed else 1


def _cmd_notify(args: argparse.Namespace) -> int:
    cfg = load_bench_config()
    res = send_notification(
        args.title,
        args.message,
        webhook_url=args.webhook or cfg.notify_webhook_url,
        desktop=not args.no_desktop,
    )
    if args.json:
        print(json.dumps(asdict(res), indent=2))
    else:
        status = []
        if res.desktop_sent:
            status.append("desktop")
        if res.webhook_sent:
            status.append("webhook")
        print(f"notified via: {', '.join(status) if status else 'none'}")
        for err in res.errors:
            print(f"warning: {err}", file=sys.stderr)
    return 0 if (res.desktop_sent or res.webhook_sent) else 1


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="python -m lockin_host",
        description="Host serial CLI, frequency counter, and safe flash wrapper for NUCLEO-G474RE",
    )
    sub = parser.add_subparsers(dest="subcommand", required=True)

    p_ports = sub.add_parser("ports", help="List detected serial ports")
    p_ports.add_argument("--json", action="store_true", help="Output JSON")
    p_ports.set_defaults(func=_cmd_ports)

    p_cmd = sub.add_parser("cmd", help="Run one console command in host mode")
    p_cmd.add_argument("command", help="Command string, e.g. 'clock' or '*IDN?'")
    p_cmd.add_argument("--port", default="", help="Override serial port")
    p_cmd.add_argument("--serial", default="", help="Override ST-LINK USB serial number")
    p_cmd.add_argument("--baud", type=int, default=0, help="Override baud rate")
    p_cmd.add_argument("--timeout", type=float, default=2.0, help="Timeout in seconds")
    p_cmd.add_argument("--redact-uid", action="store_true", help="Redact MCU 96-bit UID in *IDN?")
    p_cmd.add_argument("--json", action="store_true", help="Output JSON")

    p_cap = sub.add_parser("capture", help="Burst-capture the DAC loopback and analyze it")
    p_cap.add_argument("--k", type=int, default=82, help="Coherent bin (f = k * f_s / 8192)")
    p_cap.add_argument("--amp", type=int, default=None, help="DAC peak amplitude in codes")
    p_cap.add_argument("--out", default="", help="Save the raw frame to this file")
    p_cap.add_argument("--port", default="", help="Override serial port")
    p_cap.add_argument("--serial", default="", help="Override ST-LINK USB serial number")
    p_cap.add_argument("--baud", type=int, default=0, help="Override baud rate")
    p_cap.add_argument("--timeout", type=float, default=5.0, help="Timeout in seconds")
    p_cap.set_defaults(func=_cmd_capture)
    p_cmd.set_defaults(func=_cmd_console)

    p_freq = sub.add_parser("freq", help="Read calibrated frequency from the Arduino UNO counter")
    p_freq.add_argument("--port", default="", help="Override counter serial port")
    p_freq.add_argument("--serial", default="", help="Override counter USB serial number")
    p_freq.add_argument("--baud", type=int, default=0, help="Override baud rate")
    p_freq.add_argument("--timeout", type=float, default=5.0, help="Timeout in seconds")
    p_freq.add_argument("--samples", type=int, default=1, help="Number of readings to collect")
    p_freq.add_argument("--json", action="store_true", help="Output JSON")
    p_freq.set_defaults(func=_cmd_freq)

    p_flash = sub.add_parser("flash", help="Safely flash firmware over SWD (mode=UR + board lock)")
    p_flash.add_argument("elf", nargs="?", default="", help="Path to lockin.elf (default: build/target/lockin.elf)")
    p_flash.add_argument("--serial", default="", help="Override ST-LINK USB serial number")
    p_flash.add_argument("--cli", default="", help="Override STM32_Programmer_CLI path")
    p_flash.add_argument("--dry-run", action="store_true", help="Print command without flashing")
    p_flash.add_argument("--json", action="store_true", help="Output JSON")
    p_flash.set_defaults(func=_cmd_flash)

    p_hil = sub.add_parser("hil", help="Run build -> flash -> pytest --hw and write HIL report")
    p_hil.add_argument("--phase", type=int, default=1, help="Phase number for results/phase<N>/hil/")
    p_hil.add_argument("--no-build", action="store_true", help="Skip firmware CMake build")
    p_hil.add_argument("--no-flash", action="store_true", help="Skip flashing the Nucleo")
    p_hil.add_argument("--require-counter", action="store_true", help="Fail if Arduino counter is absent")
    p_hil.add_argument("--reboot-wait", type=float, default=1.0, help="Seconds to wait after flash reset")
    p_hil.add_argument("--report", default="", help="Override output markdown report path")
    p_hil.add_argument("--json", action="store_true", help="Output JSON summary")
    p_hil.set_defaults(func=_cmd_hil)

    p_notify = sub.add_parser("notify", help="Send a desktop/webhook hand-off notification")
    p_notify.add_argument("title", help="Short notification title (e.g. 'HW-REQUEST 2')")
    p_notify.add_argument("message", help="Notification body text")
    p_notify.add_argument("--webhook", default="", help="Override webhook URL from .bench.local.toml")
    p_notify.add_argument("--no-desktop", action="store_true", help="Skip desktop toast notification")
    p_notify.add_argument("--json", action="store_true", help="Output JSON summary")
    p_notify.set_defaults(func=_cmd_notify)

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        return args.func(args)
    except (BoardLockedError, CaptureError, ConsoleError, CounterError, FlashError, PortNotFoundError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
