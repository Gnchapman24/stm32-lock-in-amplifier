"""Lock-in measurement device on the host side (Phase 2.2, D3, D10, D12, D14).

- ``alpha_q31_for`` / ``settle_time``: the same formulas as
  ``sim/lockin/demod.py`` and ``sim/lockin/pipeline.py`` (D10: the firmware
  receives alpha as a Q31 integer, never tau).
- ``parse_meas`` / ``parse_ref``: parse the firmware's ``meas?`` and ``ref?``
  replies (key=value text, integer-scaled numbers, D42).
- ``check_reference``: compare one ISR reference block (hardware CORDIC) with
  the ideal model reference within the D12 tolerance, and check that the
  phase is ``harm * (n - lag) * delta`` (D43 one-sample compensation).
- ``LockIn``: a thin driver around ``HostConsole`` for scripts and HIL tests.

Pure Python, no numpy.
"""

from __future__ import annotations

from dataclasses import dataclass
import math
import time

from .console import HostConsole

FS_HZ = 100_000
Q31_ONE = 1 << 31
Q31_MAX = Q31_ONE - 1
Q31_MIN = -Q31_ONE
CORDIC_MAX_ERR_Q31 = 4096          # firmware/src/lib/cordic_check.h (D12)
VREF = 3.3
SETTLE_TAUS = {1: 4.61, 2: 6.64, 3: 8.41, 4: 10.05}


class LockInError(RuntimeError):
    """Firmware rejected a command or replied in an unexpected format."""


def q31_from_float(x: float) -> int:
    """Round half up and saturate, like sim/lockin/q31.from_float."""
    v = math.floor(x * Q31_ONE + 0.5)
    return max(Q31_MIN, min(Q31_MAX, v))


def alpha_q31_for(tau: float, t_sample: float) -> int:
    """alpha = 1 - exp(-T/tau) as Q31 (>= 1), as sim/lockin/demod.alpha_q31_for."""
    if tau <= 0 or t_sample <= 0:
        raise ValueError("tau and t_sample must be > 0")
    return max(1, q31_from_float(-math.expm1(-t_sample / tau)))


def delta_for(f_hz: float, fs: float = FS_HZ) -> int:
    return int(math.floor(f_hz / fs * 2**32 + 0.5)) & 0xFFFFFFFF


def t_iir(f_hz: float, m: int, sync: bool, fs: float = FS_HZ) -> float:
    """Sample period of the IIR stage (sim pipeline.Config.t_iir)."""
    return 1.0 / (delta_for(f_hz, fs) * fs / 2**32) if sync else m / fs


def settle_time(tau: float, order: int) -> float:
    """99 % settling of the IIR cascade (sim pipeline.settle_time)."""
    return SETTLE_TAUS[order] * tau


def _kv(tokens: list[str]) -> dict[str, str]:
    out: dict[str, str] = {}
    for t in tokens:
        if "=" in t:
            k, v = t.split("=", 1)
            out[k] = v
    return out


@dataclass(frozen=True)
class Channel:
    r_q31: float
    vrms: float
    theta_deg: float


@dataclass(frozen=True)
class Meas:
    n: int
    gen: int
    f_hz: float
    harm: int
    xy: tuple[int, int, int, int]
    ch1: Channel
    ch2: Channel
    h_ok: bool
    h_mag: float
    h_deg: float
    h_re: float
    h_im: float

    @property
    def h(self) -> complex:
        return complex(self.h_re, self.h_im)


def _float(s: str) -> float:
    if s in ("ovf", "-ovf"):
        raise LockInError(f"firmware value overflow: {s}")
    return float(s)


def parse_meas(lines: list[str]) -> Meas:
    """Parse the four-line ``meas?`` reply."""
    by_head: dict[str, dict[str, str]] = {}
    for line in lines:
        parts = line.split()
        if parts:
            by_head[parts[0]] = _kv(parts[1:])
    m = by_head.get("meas")
    if m is None or m.get("run") != "1":
        raise LockInError(f"lock-in not running: {lines!r}")
    try:
        chs = []
        for name in ("ch1", "ch2"):
            c = by_head[name]
            chs.append(Channel(_float(c["R"]), _float(c["Vrms"]), _float(c["theta_deg"])))
        h = by_head["H"]
        return Meas(
            n=int(m["n"]), gen=int(m["gen"]), f_hz=float(m["f"]), harm=int(m["harm"]),
            xy=(int(m["X1"]), int(m["Y1"]), int(m["X2"]), int(m["Y2"])),
            ch1=chs[0], ch2=chs[1],
            h_ok=h["ok"] == "1", h_mag=_float(h["mag"]), h_deg=_float(h["deg"]),
            h_re=_float(h["re"]), h_im=_float(h["im"]),
        )
    except (KeyError, ValueError) as exc:
        raise LockInError(f"bad meas? reply: {lines!r}") from exc


@dataclass(frozen=True)
class RefBlock:
    n0: int
    harm: int
    lag: int
    delta: int
    samples: list[tuple[int, int, int, int]]   # (index in block, phase, sin, cos)


def parse_ref(lines: list[str]) -> RefBlock:
    """Parse one ``ref? <part>`` reply (header line + 16 sample lines)."""
    if not lines or not lines[0].startswith("ref "):
        raise LockInError(f"bad ref? reply: {lines!r}")
    h = _kv(lines[0].split()[1:])
    samples = []
    for line in lines[1:]:
        i, p, s, c = (int(v) for v in line.split())
        samples.append((i, p, s, c))
    return RefBlock(int(h["n0"]), int(h["harm"]), int(h["lag"]), int(h["delta"]), samples)


@dataclass(frozen=True)
class RefCheck:
    n_samples: int
    max_err_q31: int        # max |hw - ideal| over sin and cos
    phase_errors: int       # samples whose phase != (n - lag) * delta


def check_reference(blocks: list[RefBlock]) -> RefCheck:
    """D12: hardware CORDIC sin/cos vs the ideal model reference (rounded
    sin/cos of 2*pi*k*p/2^32), and the D43 phase relation p = (n - lag) * delta."""
    n = 0
    max_err = 0
    bad_phase = 0
    for b in blocks:
        for i, p, s, c in b.samples:
            n += 1
            if p != ((b.n0 + i - b.lag) * b.delta) & 0xFFFFFFFF:
                bad_phase += 1
            ang = 2 * math.pi * ((p * b.harm) & 0xFFFFFFFF) / 2**32
            max_err = max(max_err, abs(s - q31_from_float(math.sin(ang))),
                          abs(c - q31_from_float(math.cos(ang))))
    return RefCheck(n, max_err, bad_phase)


def predicted_r_q31(amp_codes: float) -> float:
    """Loopback R for a DAC peak amplitude in codes: X = A/2 with A = amp * 2^19."""
    return amp_codes * 2**18


def predicted_vrms(amp_codes: float, vref: float = VREF) -> float:
    return amp_codes * vref / 4096 / math.sqrt(2)


class LockIn:
    """Configure and read the firmware lock-in over a host-mode console."""

    def __init__(self, con: HostConsole) -> None:
        self.con = con

    def _cmd(self, cmd: str, timeout: float = 2.0) -> list[str]:
        lines = self.con.command(cmd, timeout=timeout)
        for line in lines:
            if line.startswith("error") or line.startswith("usage"):
                raise LockInError(f"{cmd!r}: {line}")
        return lines

    def configure(self, *, f_hz: float, amp: int | None = None, harm: int = 1, m: int = 16,
                  sync: bool = False, tau: float = 0.01, order: int = 2, lag: int = 1) -> float:
        """Start at f_hz with a configuration that is valid at any frequency,
        then set each parameter (each change restarts the filters from zero,
        so only the last one matters for settling). Returns the settle time."""
        self._cmd("freq stop")
        self._cmd("harm 1")
        self._cmd("sync off")
        self._cmd(f"freq {f_hz:.3f}" + (f" {amp}" if amp is not None else ""))
        self._cmd(f"harm {harm}")
        self._cmd(f"decim {m}")
        self._cmd(f"sync {'on' if sync else 'off'}")
        self._cmd(f"order {order}")
        self._cmd(f"reflag {lag}")
        self._cmd(f"alpha {alpha_q31_for(tau, t_iir(f_hz, m, sync))}")
        return settle_time(tau, order)

    def meas(self) -> Meas:
        return parse_meas(self._cmd("meas?"))

    def settled_meas(self, settle_s: float, extra_s: float = 0.05) -> Meas:
        time.sleep(settle_s + extra_s)
        return self.meas()

    def reference(self) -> list[RefBlock]:
        """Latch one ISR block and read all four parts of it."""
        return [parse_ref(self._cmd("ref?" if part == 0 else f"ref? {part}"))
                for part in range(4)]

    def isr_max_us(self) -> float:
        line = self.con.command("adc")[0]
        cyc = int(line.split("isr=")[1].split("..")[1].split()[0])
        return cyc / 170.0

    def stop(self) -> None:
        self._cmd("freq stop")
