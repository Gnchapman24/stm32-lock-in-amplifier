"""Unit tests for burst-capture frame parsing and loopback analysis (no hardware)."""

from __future__ import annotations

import math
import struct
import zlib

import pytest

from lockin_host.capture import (
    HEADER_SIZE,
    CaptureError,
    analyze_loopback,
    build_frame,
    parse_frame,
    read_capture,
)
from lockin_host.console import HostConsole

N = 8192
FS = 100000


def _sine(k: int, amp: float, phase: float, dc: float = 2048.0, h2: float = 0.0,
          delay_samples: float = 0.0) -> list[int]:
    w = 2 * math.pi * k / N
    return [
        int(round(dc + amp * math.sin(w * (n - delay_samples) + phase)
                  + h2 * math.sin(2 * (w * (n - delay_samples) + phase))))
        for n in range(N)
    ]


def test_header_layout_matches_firmware_offsets() -> None:
    frame = build_frame(ch1=[1, 2, 3, 4], ch2=[5, 6, 7, 8], delta=0x12345678, phase0=0x9ABCDEF0,
                        amp=-2, seq=7, alt_err=1, adc_ovr=2, cndtr_err=3, dma_err=4, dac_udr=5)
    assert HEADER_SIZE == 60 and HEADER_SIZE % 4 == 0
    assert frame[0:4] == b"LKCP"
    assert struct.unpack_from("<HH", frame, 4) == (1, 60)
    assert struct.unpack_from("<IIIII", frame, 8) == (16, 4, FS, 0x12345678, 0x9ABCDEF0)
    assert struct.unpack_from("<i", frame, 28) == (-2,)
    assert struct.unpack_from("<6I", frame, 32) == (7, 1, 2, 3, 4, 5)
    # Payload: ADC1 low half, ADC2 high half.
    assert struct.unpack_from("<I", frame, 60) == ((5 << 16) | 1,)
    assert len(frame) == 60 + 16 + 4


def test_parse_roundtrip_and_crc() -> None:
    frame = build_frame(ch1=[100, 4095, 0], ch2=[200, 1, 2048], delta=1 << 19)
    cap = parse_frame(frame)
    assert cap.ch1 == [100, 4095, 0]
    assert cap.ch2 == [200, 1, 2048]
    assert cap.crc == zlib.crc32(frame[:-4])
    assert cap.header.d23_clean


@pytest.mark.parametrize("pos", [0, 10, 60, 70])
def test_parse_rejects_corruption(pos: int) -> None:
    frame = bytearray(build_frame(ch1=[1, 2, 3], ch2=[4, 5, 6]))
    frame[pos] ^= 0x01
    with pytest.raises(CaptureError):
        parse_frame(bytes(frame))


def test_parse_rejects_truncation() -> None:
    frame = build_frame(ch1=[1, 2, 3], ch2=[4, 5, 6])
    with pytest.raises(CaptureError):
        parse_frame(frame[:-1])


def test_analysis_on_synthetic_loopback() -> None:
    k, amp = 82, 1600
    phase0 = 0x40000000                      # 90 degrees
    ref = 2 * math.pi * phase0 / 2**32
    ch1 = _sine(k, amp, ref, h2=1.6, delay_samples=0.25)    # -60 dB 2nd harmonic, 2.5 us
    ch2 = _sine(k, amp, ref, h2=1.6, delay_samples=0.25)
    cap = parse_frame(build_frame(ch1=ch1, ch2=ch2, delta=k << 19, phase0=phase0, amp=amp))
    m = analyze_loopback(cap)
    assert m.k == k
    assert m.f_hz == pytest.approx(k * FS / N)
    assert m.ch1.amp_codes == pytest.approx(amp, rel=1e-3)
    assert m.gain_ch1 == pytest.approx(1.0, rel=1e-3)
    assert m.ch1.dc_codes == pytest.approx(2048, abs=0.1)
    assert m.ch1.thd_db == pytest.approx(-60.0, abs=0.5)
    assert m.ch1.snr_db > 70                 # only rounding noise (~ 10*log10(6*1600^2/2) = 76.8)
    assert m.delay_ch1_us == pytest.approx(2.5, abs=0.01)
    assert m.skew_ns == pytest.approx(0.0, abs=0.1)
    assert m.max_abs_diff == 0


def test_analysis_measures_skew() -> None:
    k, amp = 82, 1600
    ch1 = _sine(k, amp, 0.0)
    ch2 = _sine(k, amp, 0.0, delay_samples=0.01)   # 100 ns later
    m = analyze_loopback(parse_frame(build_frame(ch1=ch1, ch2=ch2, delta=k << 19, amp=amp)))
    assert m.skew_ns == pytest.approx(100.0, abs=5.0)


def test_analysis_rejects_incoherent_delta() -> None:
    cap = parse_frame(build_frame(ch1=[0] * 64, ch2=[0] * 64, delta=12345))
    with pytest.raises(CaptureError):
        analyze_loopback(cap)


class _FakeSerial:
    def __init__(self, lines: list[bytes], blob: bytes) -> None:
        self.timeout = 0.05
        self._lines = list(lines)
        self._blob = bytearray(blob)
        self.written: list[bytes] = []

    def write(self, data: bytes) -> int:
        self.written.append(data)
        return len(data)

    def flush(self) -> None:
        pass

    def readline(self) -> bytes:
        return self._lines.pop(0) if self._lines else b""

    def read(self, size: int = 1) -> bytes:
        chunk = bytes(self._blob[: min(size, 1000)])     # deliver in pieces
        del self._blob[: len(chunk)]
        return chunk

    def reset_input_buffer(self) -> None:
        pass

    def close(self) -> None:
        pass


def test_read_capture_over_fake_serial() -> None:
    frame = build_frame(ch1=list(range(2048)), ch2=list(range(2048)), delta=1 << 19)
    ser = _FakeSerial(
        [b"mode host\n", b"#END\n", b"capture armed: k=82\n", b"#END\n",
         f"#CAPTURE {len(frame)}\n".encode()],
        frame,
    )
    con = HostConsole(ser)
    lines, got = read_capture(con, k=82, timeout=1.0)
    assert lines == ["capture armed: k=82"]
    assert got == frame
    assert ser.written[-1] == b"capture 82\n"


def test_read_capture_firmware_abort() -> None:
    ser = _FakeSerial([b"#END\n", b"capture armed\n", b"#END\n", b"#CAPTURE 0\n"], b"")
    with pytest.raises(CaptureError):
        read_capture(HostConsole(ser), timeout=0.5)
