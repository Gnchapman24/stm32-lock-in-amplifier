"""Demodulation chain: mixer -> decimator -> IIR cascade (+ optional sync filter).

Each stage has a float version (ground truth) and a Q31 version (bit-exact
model of the firmware). The Q31 IIR and sync filter are plain loops over
Python ints so they read like the C they will become.
"""
from __future__ import annotations

from dataclasses import dataclass
import math

import numpy as np
from numpy.typing import ArrayLike, NDArray
from scipy import signal as sps

from . import q31

Floats = NDArray[np.float64]
MAX_M = 64  # capped at DMA half-buffer size B = 64 (decisions D21, D40)


# ---- mixer -----------------------------------------------------------------

def mix_float(x: ArrayLike, sin_ref: ArrayLike, cos_ref: ArrayLike) -> tuple[Floats, Floats]:
    """Return (i, q) = (x*sin, x*cos), float64."""
    x = np.asarray(x, dtype=np.float64)
    return x * np.asarray(sin_ref, dtype=np.float64), x * np.asarray(cos_ref, dtype=np.float64)


def mix_q31(x: ArrayLike, sin_ref: ArrayLike, cos_ref: ArrayLike) -> tuple[q31.Q31Array, q31.Q31Array]:
    """Return (i, q) in Q31 via q31.mul.

    x in [-0.5, 0.5) (ADC) and ref in [-1, 1) -> products in [-0.5, 0.5]:
    saturation can't trigger here, and the next stages keep the 0.5 headroom.
    """
    return q31.mul(x, sin_ref), q31.mul(x, cos_ref)


# ---- decimator ---------------------------------------------------------------

@dataclass
class BoxcarState:
    """Streaming state for boxcar_q31 across arbitrary block boundaries."""
    acc: int = 0
    count: int = 0


def _check_m(m: int) -> int:
    if isinstance(m, bool) or m < 1 or m > MAX_M or (m & (m - 1)):
        raise ValueError(f"decimation factor m must be a power of two in 1..{MAX_M}")
    return m.bit_length() - 1


def boxcar_float(x: ArrayLike, m: int) -> Floats:
    """Average non-overlapping blocks of m samples (trailing partial block dropped)."""
    _check_m(m)
    x = np.asarray(x, dtype=np.float64)
    nb = len(x) // m
    return x[: nb * m].reshape(nb, m).mean(axis=1)


def boxcar_q31(x: ArrayLike, m: int,
               state: BoxcarState | None = None) -> q31.Q31Array:
    """Sum blocks of m in int64, then shift right by log2(m) with rounding.

    m is restricted to powers of two in 1..64 (D40) so normalisation is an
    exact shift, alias zones stay >= 1562.5 Hz, and each B=64 DMA block holds
    an exact integer 64/m windows. Passing `state` carries partial sums across
    arbitrary chunk sizes.
    """
    sh = _check_m(m)
    x = np.asarray(x, dtype=np.int64)
    if state is None:
        nb = len(x) // m
        if nb == 0:
            return np.empty(0, dtype=np.int64)
        sums = x[: nb * m].reshape(nb, m).sum(axis=1)
        return q31.shr_round(sums, sh)

    out: list[int] = []
    acc, cnt = state.acc, state.count
    half = (1 << (sh - 1)) if sh > 0 else 0
    for v in x.tolist():
        acc += v
        cnt += 1
        if cnt == m:
            out.append(((acc + half) >> sh) if sh > 0 else acc)
            acc = 0
            cnt = 0
    state.acc, state.count = acc, cnt
    return np.array(out, dtype=np.int64)


# ---- IIR low-pass cascade ----------------------------------------------------

def alpha_for(tau: float, t_sample: float) -> float:
    """alpha = 1 - exp(-T/tau), computed in float on the host."""
    if tau <= 0 or t_sample <= 0:
        raise ValueError("tau and t_sample must be > 0")
    return -math.expm1(-t_sample / tau)


def alpha_q31_for(tau: float, t_sample: float) -> int:
    """alpha as a Q31 integer (>= 1). The firmware receives this, not tau."""
    return max(1, int(q31.from_float(alpha_for(tau, t_sample))))


def iir_float(x: ArrayLike, alpha: float, order: int) -> Floats:
    """`order` cascaded single-pole low-pass stages, float64, zero initial state.

    y[n] = y[n-1] + alpha*(x[n] - y[n-1])  <=>  b=[alpha], a=[1, alpha-1]
    """
    y = np.asarray(x, dtype=np.float64)
    for _ in range(order):
        y = sps.lfilter([alpha], [1.0, alpha - 1.0], y)
    return y


def iir_q31_naive(x: ArrayLike, alpha_q31: int, order: int) -> q31.Q31Array:
    """32-bit state, y += mul(alpha, x - y). Exists to demonstrate the dead band (E5).

    mul() rounds alpha*e/2**31 to zero whenever |e| < 2**30 / alpha, so the
    output stalls up to that far from a constant input.
    """
    ys = [0] * order
    out = np.empty(len(x), dtype=np.int64)
    half = 1 << 30
    for n, v in enumerate(np.asarray(x, dtype=np.int64).tolist()):
        for k in range(order):
            p = alpha_q31 * (v - ys[k])
            ys[k] = ys[k] + ((p + half) >> 31)
            v = ys[k]
        out[n] = v
    return out


def iir_q31(x: ArrayLike, alpha_q31: int, order: int,
            state: list[int] | None = None) -> q31.Q31Array:
    """Wide-state IIR cascade (fixes the dead band).

    Per stage, state s is int64 in Q62 (value * 2**62):
        y  = (s + 2**30) >> 31          # rounded Q31 view of the state
        e  = x - y                      # int32: |x|,|y| <= 0.5 -> |e| < 1
        s += alpha * e                  # ARM: SMLAL (64-bit multiply-accumulate)
        x  = (s + 2**30) >> 31          # output, feeds the next stage
    The increment alpha*e is never shifted down, so nothing is lost to
    rounding; the output converges to within 0.5 LSB of a constant input.
    Range: each stage output is a convex combination of its inputs, so
    |y| <= max|x| <= 0.5 and |s| < 2**61 -- no overflow.

    `state` (list of `order` ints) is updated in place if given, so a long
    signal can be processed in blocks exactly like the firmware does.
    """
    if not 1 <= alpha_q31 <= q31.Q31_MAX:
        raise ValueError("alpha_q31 out of range")
    s = state if state is not None else [0] * order
    if len(s) != order:
        raise ValueError("state length must equal order")
    half = 1 << 30
    out = np.empty(len(x), dtype=np.int64)
    for n, v in enumerate(np.asarray(x, dtype=np.int64).tolist()):
        for k in range(order):
            e = v - ((s[k] + half) >> 31)
            s[k] += alpha_q31 * e
            v = (s[k] + half) >> 31
        out[n] = v
    return out


# ---- sync filter -------------------------------------------------------------

@dataclass
class SyncState:
    """Streaming state for sync_q31 (matches Q31-RULES.md section 7)."""
    have_prev: bool = False
    armed: bool = False
    prev_phase: int = 0
    acc: int = 0
    count: int = 0


def period_bounds(phase: ArrayLike) -> NDArray[np.int64]:
    """Indices where a new reference period starts (phase wrapped: p[n] < p[n-1])."""
    p = np.asarray(phase, dtype=np.uint32)
    if p.size < 2:
        return np.empty(0, dtype=np.int64)
    return np.flatnonzero(p[1:] < p[:-1]) + 1


def sync_float(x: ArrayLike, phase: ArrayLike) -> Floats:
    """Average x over each complete reference period (between phase wraps)."""
    x = np.asarray(x, dtype=np.float64)
    b = period_bounds(phase)
    if len(b) < 2:
        return np.empty(0, dtype=np.float64)
    return np.array([x[b[i]:b[i + 1]].mean() for i in range(len(b) - 1)], dtype=np.float64)


def sync_q31(x: ArrayLike, phase: ArrayLike,
             state: SyncState | None = None) -> q31.Q31Array:
    """Q31 average over each complete period.

    Samples per period vary by +-1 when fs/f_ref isn't an integer, so the
    int64 sum is divided by the actual count with q31.div_round (round to
    nearest, halves away from zero -- mirrors the C expression). This is
    one division per reference period, not per sample.

    Passing `state` runs the exact streaming state machine in Q31-RULES.md
    section 7 so block-by-block processing (e.g. B=64) matches one-shot
    processing bit-for-bit, including when phase0 == 0.
    """
    x_arr = np.asarray(x, dtype=np.int64)
    p_arr = np.asarray(phase, dtype=np.uint32)
    if len(x_arr) != len(p_arr):
        raise ValueError("x and phase must have the same length")

    if state is None:
        b = period_bounds(p_arr)
        out = np.empty(max(len(b) - 1, 0), dtype=np.int64)
        for i in range(len(b) - 1):
            seg = x_arr[b[i]:b[i + 1]]
            out[i] = q31.div_round(int(seg.sum()), len(seg))
        return out

    out_list: list[int] = []
    for xv, pv in zip(x_arr.tolist(), p_arr.tolist()):
        if not state.have_prev:
            state.prev_phase = pv
            state.have_prev = True
            continue
        wrapped = pv < state.prev_phase
        state.prev_phase = pv
        if wrapped:
            if state.armed:
                out_list.append(q31.div_round(state.acc, state.count))
            state.armed = True
            state.acc = xv
            state.count = 1
        elif state.armed:
            state.acc += xv
            state.count += 1
    return np.array(out_list, dtype=np.int64)
