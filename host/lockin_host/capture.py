"""Burst capture: frame parsing, CRC check, unpacking and loopback analysis (D24, D35).

Frame on the wire (firmware/src/lib/capture_frame.h), after the host-mode reply
to ``capture <k> [amp]`` ends with ``#END``:

    "#CAPTURE <frame_bytes>\\n"  header(60 B)  payload(4*n_pairs B)  crc32(4 B)

Everything is little-endian. The CRC is zlib CRC-32 over header + payload.
Pure Python (no numpy) so CI needs nothing beyond requirements.txt.
"""

from __future__ import annotations

import cmath
from dataclasses import dataclass
import math
import struct
import time
import zlib

CAPTURE_MAGIC = 0x50434B4C  # b"LKCP"
CAPTURE_VERSION = 1
HEADER_FMT = "<IHHIIIIIiIIIIIII"
HEADER_SIZE = struct.calcsize(HEADER_FMT)
assert HEADER_SIZE == 60
CAPTURE_LINE_PREFIX = "#CAPTURE "
DAC_MID = 2048
ADC_MID = 2048


class CaptureError(RuntimeError):
    """Malformed, truncated or corrupted capture frame."""


@dataclass(frozen=True)
class CaptureHeader:
    magic: int
    version: int
    header_size: int
    payload_len: int
    n_pairs: int
    fs_hz: int
    delta: int
    phase0: int
    amp: int
    seq: int
    alt_err: int
    adc_ovr: int
    cndtr_err: int
    dma_err: int
    dac_udr: int
    reserved: int

    @property
    def f_hz(self) -> float:
        return self.delta * self.fs_hz / 2**32

    @property
    def d23_clean(self) -> bool:
        return not (self.alt_err or self.adc_ovr or self.cndtr_err or self.dma_err or self.dac_udr)


@dataclass(frozen=True)
class Capture:
    header: CaptureHeader
    ch1: list[int]
    ch2: list[int]
    crc: int


def parse_frame(frame: bytes) -> Capture:
    """Validate header + zlib CRC-32 trailer and unpack CH1 (low) / CH2 (high)."""
    if len(frame) < HEADER_SIZE + 4:
        raise CaptureError(f"frame too short: {len(frame)} bytes")
    hdr = CaptureHeader(*struct.unpack_from(HEADER_FMT, frame, 0))
    if hdr.magic != CAPTURE_MAGIC:
        raise CaptureError(f"bad magic 0x{hdr.magic:08X}")
    if hdr.version != CAPTURE_VERSION or hdr.header_size != HEADER_SIZE:
        raise CaptureError(f"unsupported version {hdr.version} / header size {hdr.header_size}")
    if hdr.payload_len != 4 * hdr.n_pairs:
        raise CaptureError("payload_len != 4 * n_pairs")
    expected = HEADER_SIZE + hdr.payload_len + 4
    if len(frame) != expected:
        raise CaptureError(f"frame is {len(frame)} bytes, header says {expected}")
    body = frame[: HEADER_SIZE + hdr.payload_len]
    (crc_rx,) = struct.unpack_from("<I", frame, HEADER_SIZE + hdr.payload_len)
    crc = zlib.crc32(body)
    if crc != crc_rx:
        raise CaptureError(f"CRC mismatch: frame 0x{crc_rx:08X}, computed 0x{crc:08X}")
    words = struct.unpack_from(f"<{hdr.n_pairs}I", frame, HEADER_SIZE)
    ch1 = [w & 0xFFFF for w in words]
    ch2 = [(w >> 16) & 0xFFFF for w in words]
    return Capture(header=hdr, ch1=ch1, ch2=ch2, crc=crc)


def build_frame(header: CaptureHeader | None = None, *, ch1: list[int], ch2: list[int], **fields) -> bytes:
    """Build a frame exactly as the firmware does (used by tests and simulations)."""
    n = len(ch1)
    base = dict(
        magic=CAPTURE_MAGIC, version=CAPTURE_VERSION, header_size=HEADER_SIZE,
        payload_len=4 * n, n_pairs=n, fs_hz=100000, delta=0, phase0=0, amp=0, seq=0,
        alt_err=0, adc_ovr=0, cndtr_err=0, dma_err=0, dac_udr=0, reserved=0,
    )
    if header is not None:
        base.update(header.__dict__)
    base.update(fields)
    h = struct.pack(HEADER_FMT, *(base[k] for k in CaptureHeader.__dataclass_fields__))
    payload = struct.pack(f"<{n}I", *(((b & 0xFFFF) << 16) | (a & 0xFFFF) for a, b in zip(ch1, ch2)))
    body = h + payload
    return body + struct.pack("<I", zlib.crc32(body))


# ---------------------------------------------------------------- analysis


def _dft_bins(x: list[float], bins: list[int]) -> dict[int, complex]:
    n = len(x)
    tw = [cmath.exp(-2j * math.pi * i / n) for i in range(n)]
    out: dict[int, complex] = {}
    for m in bins:
        acc = 0j
        idx = 0
        for v in x:
            acc += v * tw[idx]
            idx += m
            if idx >= n:
                idx -= n
        out[m] = acc
    return out


def _wrap(a: float) -> float:
    return (a + math.pi) % (2 * math.pi) - math.pi


@dataclass(frozen=True)
class ChannelMetrics:
    amp_codes: float       # fundamental peak amplitude, ADC codes
    phase_rad: float       # phase of A*sin(w n + phase) at sample 0
    dc_codes: float
    thd_db: float
    snr_db: float
    sinad_db: float
    enob: float


@dataclass(frozen=True)
class LoopbackMetrics:
    f_hz: float
    k: int
    ch1: ChannelMetrics
    ch2: ChannelMetrics
    gain_ch1: float
    delay_ch1_us: float    # ADC sample vs. DAC code with the same index (D35 phase0)
    delay_ch2_us: float
    skew_ns: float         # CH2 delay - CH1 delay
    max_abs_diff: int


def _channel_metrics(x: list[int], k: int, n_harm: int) -> ChannelMetrics:
    n = len(x)
    dc = sum(x) / n
    xa = [v - dc for v in x]
    harm_bins = []
    for h in range(2, n_harm + 1):
        b = (h * k) % n
        if b > n // 2:
            b = n - b            # alias folds back into the first Nyquist zone
        if b not in (0, k) and b not in harm_bins:
            harm_bins.append(b)
    spec = _dft_bins(xa, [k, *harm_bins])
    a1 = 2 * abs(spec[k]) / n
    phase = _wrap(cmath.phase(spec[k]) + math.pi / 2)    # cos -> sin convention
    p1 = a1 * a1 / 2
    ph = sum((2 * abs(spec[b]) / n) ** 2 / 2 for b in harm_bins)
    ptot = sum(v * v for v in xa) / n
    pn = max(ptot - p1 - ph, 1e-12)
    thd_db = 10 * math.log10(max(ph, 1e-12) / p1)
    snr_db = 10 * math.log10(p1 / pn)
    sinad_db = 10 * math.log10(p1 / (pn + ph))
    return ChannelMetrics(
        amp_codes=a1, phase_rad=phase, dc_codes=dc, thd_db=thd_db, snr_db=snr_db,
        sinad_db=sinad_db, enob=(sinad_db - 1.76) / 6.02,
    )


def analyze_loopback(cap: Capture, n_harm: int = 10) -> LoopbackMetrics:
    """Coherent single-bin analysis of a capture taken at delta = k * 2^32 / N."""
    h = cap.header
    n = h.n_pairs
    if h.delta == 0 or (h.delta * n) % 2**32 != 0:
        raise CaptureError("capture is not coherent (delta must be k * 2^32 / n_pairs)")
    k = h.delta * n // 2**32
    m1 = _channel_metrics(cap.ch1, k, n_harm)
    m2 = _channel_metrics(cap.ch2, k, n_harm)
    f = h.delta * h.fs_hz / 2**32
    ref = 2 * math.pi * h.phase0 / 2**32          # DAC code phase at captured sample 0
    w = 2 * math.pi * f
    d1 = _wrap(ref - m1.phase_rad) / w
    d2 = _wrap(ref - m2.phase_rad) / w
    return LoopbackMetrics(
        f_hz=f, k=k, ch1=m1, ch2=m2,
        gain_ch1=(m1.amp_codes / h.amp) if h.amp else float("nan"),
        delay_ch1_us=d1 * 1e6, delay_ch2_us=d2 * 1e6,
        skew_ns=_wrap(m1.phase_rad - m2.phase_rad) / w * 1e9,
        max_abs_diff=max(abs(a - b) for a, b in zip(cap.ch1, cap.ch2)),
    )


# ----------------------------------------------------------- serial transfer


def read_capture(con, k: int = 82, amp: int | None = None, timeout: float = 5.0) -> tuple[list[str], bytes]:
    """Trigger a capture on a HostConsole and return (reply lines, raw frame bytes)."""
    cmd = f"capture {k}" + (f" {amp}" if amp is not None else "")
    lines = con.command(cmd, timeout=timeout)
    if not any(line.startswith("capture armed") for line in lines):
        raise CaptureError(f"capture not armed: {lines}")
    ser = con._ser
    deadline = time.monotonic() + timeout
    header_line = b""
    while time.monotonic() < deadline:
        header_line += ser.readline()
        if header_line.endswith(b"\n"):
            break
    text = header_line.decode("ascii", errors="replace").strip()
    if not text.startswith(CAPTURE_LINE_PREFIX):
        raise CaptureError(f"expected '#CAPTURE <n>', got {text!r}")
    nbytes = int(text[len(CAPTURE_LINE_PREFIX):])
    if nbytes == 0:
        raise CaptureError("firmware aborted the capture (#CAPTURE 0)")
    buf = bytearray()
    while len(buf) < nbytes and time.monotonic() < deadline:
        buf += ser.read(nbytes - len(buf))
    if len(buf) != nbytes:
        raise CaptureError(f"timeout: received {len(buf)}/{nbytes} frame bytes")
    return lines, bytes(buf)
