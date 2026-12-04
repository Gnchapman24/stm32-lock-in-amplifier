"""HIL: Phase 2.2 two-channel lock-in over the PA4 -> 1.1k -> PA0/PA1 loopback.

Both channels see the same node, so H = Z2/Z1 must be 1 at 0 deg up to the
inter-channel skew (1-3 ns in C3: < 0.02 deg at 10 kHz). R is predicted from
the DAC amplitude (X = A/2, D14), and theta ~ 0 only because the reference
lags the DAC NCO by the measured one-sample DAC->ADC delay (D43 note
2026-12-04); with reflag 0 theta must be -360 deg * k * f / fs.
Measured values are printed (-s) and recorded in results/phase2/.
"""

from __future__ import annotations

import pytest

from lockin_host.console import HostConsole
from lockin_host.lockin import (
    CORDIC_MAX_ERR_Q31,
    FS_HZ,
    LockIn,
    LockInError,
    check_reference,
    predicted_r_q31,
    predicted_vrms,
)

pytestmark = pytest.mark.hw

AMP = 1600


@pytest.fixture(scope="module")
def li(hw_console: HostConsole):
    hw_console.command("adc stop")
    hw_console.command("sample stop")
    lockin = LockIn(hw_console)
    yield lockin
    lockin.stop()


def _measure(li: LockIn, **kw):
    settle = li.configure(amp=AMP, **kw)
    return li.settled_meas(settle)


@pytest.mark.parametrize("f_hz", [1000.0, 10000.0])
def test_loopback_ratio_and_amplitude(li: LockIn, f_hz: float) -> None:
    m = _measure(li, f_hz=f_hz)
    print(f"\nf={f_hz:.0f} Hz: R1={m.ch1.r_q31:.0f} R2={m.ch2.r_q31:.0f} "
          f"(pred {predicted_r_q31(AMP):.0f}) Vrms1={m.ch1.vrms:.6f} Vrms2={m.ch2.vrms:.6f} "
          f"(pred {predicted_vrms(AMP):.6f}) th1={m.ch1.theta_deg:.4f} th2={m.ch2.theta_deg:.4f} "
          f"|H|={m.h_mag:.6f} angle(H)={m.h_deg:.4f} deg n={m.n}")
    assert m.n > 50 and m.h_ok
    # Same node on both channels: |H| = 1, angle 0 up to ADC gain/skew mismatch.
    assert abs(m.h_mag - 1.0) < 0.002
    assert abs(m.h_deg) < 0.05
    for ch in (m.ch1, m.ch2):
        # DAC amp -> ADC amp through a 1.1k into the ADC input: C3 measured +-1 %.
        assert abs(ch.r_q31 / predicted_r_q31(AMP) - 1.0) < 0.03
        assert abs(ch.vrms / predicted_vrms(AMP) - 1.0) < 0.03
        # Delay-compensated reference: theta ~ 0.
        assert abs(ch.theta_deg) < 0.1


@pytest.mark.parametrize("f_hz", [1000.0, 10000.0])
def test_theta_without_delay_compensation(li: LockIn, f_hz: float) -> None:
    m = _measure(li, f_hz=f_hz, lag=0)
    expect = -360.0 * f_hz / FS_HZ
    print(f"\nreflag 0, f={f_hz:.0f} Hz: th1={m.ch1.theta_deg:.4f} th2={m.ch2.theta_deg:.4f} "
          f"deg (expect {expect:.4f}) angle(H)={m.h_deg:.4f}")
    for ch in (m.ch1, m.ch2):
        assert abs(ch.theta_deg - expect) < 0.1
    assert abs(m.h_deg) < 0.05          # common to both channels: cancels in H


def test_harmonic_reference(li: LockIn) -> None:
    m = _measure(li, f_hz=1000.0, harm=2)
    print(f"\nharm 2 @ 1 kHz: R1={m.ch1.r_q31:.0f} R2={m.ch2.r_q31:.0f}")
    # 2nd harmonic of the loopback (THD ~ -65 dB in C3) is far below 1 % of R.
    assert m.ch1.r_q31 < 0.01 * predicted_r_q31(AMP)
    assert m.ch2.r_q31 < 0.01 * predicted_r_q31(AMP)


def test_sync_filter(li: LockIn) -> None:
    m = _measure(li, f_hz=1000.0, sync=True, order=3)
    print(f"\nsync @ 1 kHz: Vrms1={m.ch1.vrms:.6f} th1={m.ch1.theta_deg:.4f} "
          f"|H|={m.h_mag:.6f} angle(H)={m.h_deg:.4f}")
    assert abs(m.h_mag - 1.0) < 0.002 and abs(m.h_deg) < 0.05
    assert abs(m.ch1.vrms / predicted_vrms(AMP) - 1.0) < 0.03
    assert abs(m.ch1.theta_deg) < 0.1


@pytest.mark.parametrize("f_hz,harm,lag", [(1000.0, 1, 1), (7000.0, 3, 1), (3000.0, 2, 0)])
def test_cordic_reference_vs_model(li: LockIn, f_hz: float, harm: int, lag: int) -> None:
    li.configure(f_hz=f_hz, amp=AMP, harm=harm, lag=lag)
    blocks = li.reference()
    r = check_reference(blocks)
    print(f"\nref f={f_hz:.0f} k={harm} lag={lag}: {r.n_samples} samples, "
          f"max |CORDIC - model| = {r.max_err_q31} LSB (D12 limit {CORDIC_MAX_ERR_Q31})")
    assert r.n_samples == 64
    assert all(b.harm == harm and b.lag == lag for b in blocks)
    assert r.phase_errors == 0
    assert r.max_err_q31 <= CORDIC_MAX_ERR_Q31


def test_isr_budget_worst_case(li: LockIn, hw_console: HostConsole) -> None:
    li.configure(f_hz=10000.0, amp=AMP, harm=4, m=1, order=4)
    li.settled_meas(0.3)
    worst = li.isr_max_us()
    li.configure(f_hz=1000.0, amp=AMP)
    li.settled_meas(0.3)
    default = li.isr_max_us()
    stats = "\n".join(hw_console.command("adc"))
    print(f"\nISR max: default (M=16, order 2) {default:.1f} us, "
          f"worst (M=1, order 4) {worst:.1f} us of 640 us")
    assert "alt=0 ovr=0 cndtr=0 dma=0 udr=0" in stats, stats
    assert default < 200.0
    assert worst < 0.5 * 640.0


@pytest.mark.parametrize("cmd", ["decim 3", "order 5", "harm 0", "harm 64", "reflag 2",
                                 "alpha 0", "freq 60000", "freq abc"])
def test_rejects_bad_config(li: LockIn, cmd: str) -> None:
    li.configure(f_hz=10000.0, amp=AMP)
    with pytest.raises(LockInError):
        li._cmd(cmd)


def test_sync_rejected_above_fs_over_50(li: LockIn) -> None:
    li.configure(f_hz=10000.0, amp=AMP)
    with pytest.raises(LockInError):
        li._cmd("sync on")


def test_meas_when_stopped(li: LockIn, hw_console: HostConsole) -> None:
    li.stop()
    assert hw_console.command("meas?") == ["meas run=0"]
