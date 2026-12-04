"""Unit tests for the host side of the lock-in (no hardware)."""

from __future__ import annotations

import json
import math
from pathlib import Path

import pytest

from lockin_host.lockin import (
    CORDIC_MAX_ERR_Q31,
    LockInError,
    RefBlock,
    alpha_q31_for,
    check_reference,
    delta_for,
    parse_meas,
    parse_ref,
    predicted_r_q31,
    predicted_vrms,
    q31_from_float,
    settle_time,
)

VECTORS = Path(__file__).resolve().parents[2] / "sim" / "vectors"

MEAS_REPLY = [
    "meas run=1 n=7808 gen=1 f=1000.000 harm=1 X1=419356901 Y1=38180 X2=419326544 Y2=32279",
    "ch1 R=419356896 Vrms=0.911345 theta_deg=0.0052",
    "ch2 R=419326528 Vrms=0.911279 theta_deg=0.0044",
    "H ok=1 mag=0.999928 deg=-0.0008 re=0.999928 im=-0.000014",
]


@pytest.mark.parametrize("case", ["basic_1k", "sync_1030", "harm2_order4", "clip_edge", "q31_edges"])
def test_alpha_matches_sim_vectors(case: str) -> None:
    cfg = json.loads((VECTORS / case / "config.json").read_text())
    assert alpha_q31_for(cfg["tau"], cfg["t_iir"]) == cfg["alpha_q31"]
    assert delta_for(cfg["f_ref"], cfg["fs"]) == cfg["delta"]


def test_q31_from_float_rounds_and_saturates() -> None:
    assert q31_from_float(0.5) == 1 << 30
    assert q31_from_float(1.0) == (1 << 31) - 1
    assert q31_from_float(-1.0) == -(1 << 31)
    assert q31_from_float(-0.5 / 2**31) == 0       # half rounds up


def test_settle_and_predictions() -> None:
    assert settle_time(0.01, 2) == pytest.approx(0.0664)
    assert predicted_r_q31(1600) == 1600 * 2**18
    assert predicted_vrms(1600) == pytest.approx(0.911505, abs=1e-6)


def test_parse_meas() -> None:
    m = parse_meas(MEAS_REPLY)
    assert m.n == 7808 and m.gen == 1 and m.harm == 1 and m.f_hz == 1000.0
    assert m.xy == (419356901, 38180, 419326544, 32279)
    assert m.ch1.vrms == pytest.approx(0.911345)
    assert m.ch2.theta_deg == pytest.approx(0.0044)
    assert m.h_ok and m.h_mag == pytest.approx(0.999928)
    assert m.h == complex(0.999928, -0.000014)


def test_parse_meas_errors() -> None:
    with pytest.raises(LockInError):
        parse_meas(["meas run=0"])
    with pytest.raises(LockInError):
        parse_meas(MEAS_REPLY[:2])
    bad = list(MEAS_REPLY)
    bad[3] = "H ok=1 mag=ovf deg=0 re=0 im=0"
    with pytest.raises(LockInError):
        parse_meas(bad)


def _ideal_block(n0: int, harm: int, lag: int, delta: int, err: int = 0) -> RefBlock:
    samples = []
    for i in range(16):
        p = ((n0 + i - lag) * delta) & 0xFFFFFFFF
        a = 2 * math.pi * ((p * harm) & 0xFFFFFFFF) / 2**32
        samples.append((i, p, q31_from_float(math.sin(a)) + err, q31_from_float(math.cos(a))))
    return RefBlock(n0, harm, lag, delta, samples)


def test_parse_ref_and_check() -> None:
    lines = ["ref n0=128 part=0 harm=2 lag=1 delta=42949673"]
    b = _ideal_block(128, 2, 1, 42949673)
    lines += [f"{i} {p} {s} {c}" for i, p, s, c in b.samples]
    parsed = parse_ref(lines)
    assert parsed == b
    r = check_reference([parsed])
    assert r.n_samples == 16 and r.max_err_q31 == 0 and r.phase_errors == 0


def test_check_reference_detects_errors() -> None:
    r = check_reference([_ideal_block(64, 1, 1, 12345678, err=CORDIC_MAX_ERR_Q31 + 1)])
    assert r.max_err_q31 == CORDIC_MAX_ERR_Q31 + 1
    # A block labelled lag=1 whose phases were generated without the lag.
    b = _ideal_block(64, 1, 0, 12345678)
    r = check_reference([RefBlock(b.n0, b.harm, 1, b.delta, b.samples)])
    assert r.phase_errors == 16
    with pytest.raises(LockInError):
        parse_ref(["nope"])
