"""HIL: Stage C3 checksummed binary burst capture over the PA4 -> 1.1k -> PA0/PA1 loopback.

Thresholds are deliberately loose bounds from physics (12-bit DAC -> 12-bit ADC,
simultaneous dual sampling); measured values are recorded in results/phase1/.
"""

from __future__ import annotations

import pytest

from lockin_host.capture import analyze_loopback, parse_frame, read_capture
from lockin_host.console import HostConsole

pytestmark = pytest.mark.hw

K = 82          # 82 * 100 kHz / 8192 = 1000.98 Hz, coherent
AMP = 1600


@pytest.fixture(scope="module")
def capture(hw_console: HostConsole):
    hw_console.command("adc stop")
    hw_console.command("sample stop")
    _, frame = read_capture(hw_console, k=K, amp=AMP, timeout=5.0)
    return parse_frame(frame)            # raises on CRC / header mismatch


def test_crc_hw_self_test(hw_console: HostConsole) -> None:
    text = "\n".join(hw_console.command("capture check"))
    assert "capture check PASS" in text, text


def test_capture_refused_in_console_mode_semantics(hw_console: HostConsole) -> None:
    # Bad argument is rejected with a usage line and no binary follows.
    text = "\n".join(hw_console.command("capture 0"))
    assert "usage" in text, text


def test_capture_frame_header(capture) -> None:
    h = capture.header
    assert h.n_pairs == 8192 and h.payload_len == 32768
    assert h.fs_hz == 100000
    assert h.delta == K << 19
    assert h.amp == AMP
    assert h.d23_clean, h
    assert all(0 <= v <= 4095 for v in capture.ch1)
    assert all(0 <= v <= 4095 for v in capture.ch2)


def test_capture_back_to_back_sequence(hw_console: HostConsole, capture) -> None:
    _, frame = read_capture(hw_console, k=K, amp=AMP, timeout=5.0)
    second = parse_frame(frame)
    assert second.header.seq == capture.header.seq + 1
    assert second.header.d23_clean
    # Console is usable right after a frame.
    assert hw_console.command("*IDN?")[0].startswith("stm32-lock-in-amplifier,")


def test_loopback_metrics(capture) -> None:
    m = analyze_loopback(capture)
    print(
        f"\nC3 loopback f={m.f_hz:.3f} Hz: "
        f"CH1 A={m.ch1.amp_codes:.1f} THD={m.ch1.thd_db:.1f} dB SNR={m.ch1.snr_db:.1f} dB "
        f"ENOB={m.ch1.enob:.2f} | CH2 A={m.ch2.amp_codes:.1f} THD={m.ch2.thd_db:.1f} dB "
        f"SNR={m.ch2.snr_db:.1f} dB | delay CH1={m.delay_ch1_us:.3f} us "
        f"CH2={m.delay_ch2_us:.3f} us skew={m.skew_ns:.2f} ns max_diff={m.max_abs_diff}"
    )
    for ch in (m.ch1, m.ch2):
        assert 0.9 * AMP < ch.amp_codes < 1.1 * AMP
        assert abs(ch.dc_codes - 2048) < 60
        assert ch.thd_db < -50.0
        assert ch.snr_db > 50.0
    # One DAC/ADC period (10 us) bounds any pipeline offset either way.
    assert -10.0 < m.delay_ch1_us < 20.0
    # Simultaneous dual sampling of the same node: no inter-channel skew.
    assert abs(m.skew_ns) < 50.0
