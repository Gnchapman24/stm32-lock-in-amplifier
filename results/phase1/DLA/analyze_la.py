"""Analyze sigrok .sr logic captures for the C3 timing check.

Channels (standing LA wiring, docs/bench.md): D0 = PB10 TIM2_CH3 sample clock,
D1 = PA9 DBG_ISR (high while the DMA ISR runs), D2 = PA10 DBG_AUX (LPUART1 TX busy).

Usage: python analyze_la.py capture.sr [...]
Only the standard library is used.
"""
import configparser
import statistics as st
import sys
import zipfile


def load(path):
    z = zipfile.ZipFile(path)
    meta = configparser.ConfigParser()
    meta.read_string(z.read("metadata").decode())
    dev = meta["device 1"]
    rate_s = dev["samplerate"].split()
    mult = {"Hz": 1, "kHz": 1e3, "MHz": 1e6, "GHz": 1e9}[rate_s[1]]
    rate = float(rate_s[0]) * mult
    cap = dev["capturefile"]
    names = sorted((n for n in z.namelist() if n.startswith(cap + "-")),
                   key=lambda n: int(n.rsplit("-", 1)[1]))
    data = b"".join(z.read(n) for n in names)
    # map probe names to bit positions
    bits = {dev[k]: int(k[5:]) - 1 for k in dev if k.startswith("probe")}
    return rate, data, bits


def edges(data, bit):
    """Return (rising, falling) sample indices for one bit."""
    m = 1 << bit
    rise, fall = [], []
    prev = data[0] & m
    for i in range(1, len(data)):
        v = data[i] & m
        if v != prev:
            (rise if v else fall).append(i)
            prev = v
    return rise, fall


def pulses(rise, fall):
    """Pair each rising edge with the next falling edge -> (start, end)."""
    out, j = [], 0
    for r in rise:
        while j < len(fall) and fall[j] <= r:
            j += 1
        if j == len(fall):
            break
        out.append((r, fall[j]))
    return out


def stats(xs, unit=1e6, fmt="{:.3f}"):
    if not xs:
        return "n=0"
    xs = [x * unit for x in xs]
    return ("n={} min={} med={} max={} sd={}".format(
        len(xs), fmt.format(min(xs)), fmt.format(st.median(xs)),
        fmt.format(max(xs)), fmt.format(st.pstdev(xs))))


def analyze(path):
    rate, data, bits = load(path)
    dt = 1.0 / rate
    n = len(data)
    print(f"== {path}\n  rate={rate/1e6:g} MS/s samples={n} span={n*dt*1e3:.3f} ms "
          f"resolution={dt*1e9:.2f} ns")
    if n < 2:
        return
    clk_r, clk_f = edges(data, bits.get("D0", 0))
    isr_r, isr_f = edges(data, bits.get("D1", 1))
    tx_r, tx_f = edges(data, bits.get("D2", 2))

    per = [(b - a) * dt for a, b in zip(clk_r, clk_r[1:])]
    hi = [(f - r) * dt for r, f in pulses(clk_r, clk_f)]
    print(f"  PB10 period us: {stats(per)}")
    if per:
        print(f"  PB10 freq = {1/st.mean(per):.1f} Hz, high time us: {stats(hi)}")

    isr = pulses(isr_r, isr_f)
    dur = [(f - r) * dt for r, f in isr]
    print(f"  PA9 ISR duration us: {stats(dur)}")
    ip = [(b - a) * dt for a, b in zip(isr_r, isr_r[1:])]
    print(f"  PA9 ISR period us: {stats(ip)}")
    if isr:
        span = (isr[-1][0] - isr[0][0]) * dt
        if span > 0 and len(isr) > 1:
            busy = sum(dur[:-1])
            print(f"  ISR duty = {100*busy/span:.2f} %")
    # latency: last PB10 rising edge at or before the ISR rise
    lat = []
    for r, _ in isr:
        k = None
        for c in reversed(clk_r):
            if c <= r:
                k = c
                break
        if k is not None:
            lat.append((r - k) * dt)
    print(f"  PB10 rise -> PA9 rise us (last clock edge before ISR): {stats(lat)}")

    tx = pulses(tx_r, tx_f)
    if tx or (data[0] >> bits.get("D2", 2)) & 1:
        txd = [(f - r) * dt for r, f in tx]
        print(f"  PA10 TX-busy pulses us: {stats(txd)}")
        txbusy = sum(txd)
        print(f"  TX busy fraction = {100*txbusy/(n*dt):.2f} %")
        # ISR starts that occur while TX is busy, and their duration
        ov = [(f - r) * dt for r, f in isr
              if any(a <= r < b for a, b in tx)]
        print(f"  ISRs starting during TX busy: {len(ov)} / {len(isr)}; "
              f"duration us {stats(ov)}")
        lat_tx = [lat[i] for i, (r, _) in enumerate(isr)
                  if i < len(lat) and any(a <= r < b for a, b in tx)]
        print(f"  latency during TX us: {stats(lat_tx)}")
    else:
        print("  PA10: no TX activity")


if __name__ == "__main__":
    for p in sys.argv[1:]:
        analyze(p)
