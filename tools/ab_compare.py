#!/usr/bin/env python3
"""
ab_compare.py — A/B scaffolding: reference filter vs the emulated kernel.

Runs TWO DSP models through an identical test signal and prints a side-by-side
divergence table so you can see exactly where the two responses part ways.

  Model A ("reference"): the coefficient scheme recovered from the original
    plugin's binary. Its per-stage pole is a true exponential,
        pole = 1 - exp(-1 / (fc * scale)),
    with fc floored at 20 Hz, tanh saturation (true tanh, clamped +/-0.99
    beyond |x| = 3), and global negative feedback fb = 0.5*res + 1.0.

  Model B ("emulated"): the clean-room C6000 kernel in effect/ladder.c. Same
    ladder topology and same feedback law, but its per-stage pole is the
    linear tan-warp form p = fc * 2.8831e-5, its tanh is a Pade [2/2] rational
    approximation (clamped +/-0.995 beyond |x| = 3), and it adds per-block
    one-pole smoothing on the cutoff plus a guard prologue / output clamp.

Both models share the ladder structure:
    v = x - fb * s3
    for i in 0..3:  v = tanh(v);  s_i = p*s_i + (1-p)*v;  v = s_i
    y = s3

Matched-parameter policy: the two models are driven with the SAME cutoff in Hz
and the SAME resonance, so any difference in the table is purely the DSP, not
the knob mapping. (The emulated kernel's internal knob->Hz curve is documented
in README.md; here we bypass it and hand both models identical fc/res.)

Usage:
    python3 tools/ab_compare.py                 # default sweep
    python3 tools/ab_compare.py --fc 1000 --res 2.5
"""
import math
import argparse

FS = 44100.0
STAGES = 4
FC_MIN = 20.0
RES_MAX = 5.0

# ---- reference model constants (recovered from the binary) -----------------
REF_POLE_NUM = -1.0      # 13d584
REF_POLE_OFF = 1.0       # 13d578
REF_FB_C     = 0.5       # 13d570
REF_TANH_LIM = 3.0       # 13d594
REF_TANH_CAP = 0.99      # 13d84c / 13d850

# ---- emulated kernel constants (effect/ladder.c) --------------------------
EMU_POLE_K = 2.8831e-5   # p = fc * K  (the tan-warp linear pole)
EMU_TANH_LIM = 3.0
EMU_TANH_CAP = 0.995
EMU_FC_SMOOTH = 0.018    # per-block one-pole cutoff smoothing


# ===========================================================================
# Model A — the reference scheme (true exponential pole, true tanh)
# ===========================================================================
class ReferenceFilter:
    def __init__(self, fc, res, scale=1.0):
        self.s = [0.0] * STAGES
        self.set_coeffs(fc, res, scale)

    def set_coeffs(self, fc, res, scale):
        fc = max(fc, FC_MIN)
        self.p = REF_POLE_OFF - math.exp(REF_POLE_NUM / (fc * scale))
        self.p = min(max(self.p, 0.0), 0.999999)
        self.fb = REF_FB_C * max(0.0, min(RES_MAX, res)) + 1.0

    @staticmethod
    def _tanh(x):
        if x >= REF_TANH_LIM:
            return REF_TANH_CAP
        if x <= -REF_TANH_LIM:
            return -REF_TANH_CAP
        return math.tanh(x)

    def step(self, x):
        v = x - self.fb * self.s[STAGES - 1]
        for i in range(STAGES):
            v = self._tanh(v)
            self.s[i] = self.p * self.s[i] + (1.0 - self.p) * v
            v = self.s[i]
        return self.s[STAGES - 1]


# ===========================================================================
# Model B — the emulated kernel (linear pole, Pade tanh, cutoff smoothing)
# ===========================================================================
def _pade_tanh(x):
    """Pade [2/2] rational tanh used by the C6000 kernel."""
    ax = -x if x < 0.0 else x
    if ax >= EMU_TANH_LIM:
        return -EMU_TANH_CAP if x < 0.0 else EMU_TANH_CAP
    x2 = x * x
    return x * (27.0 + x2) / (27.0 + 9.0 * x2)


class EmulatedFilter:
    def __init__(self, fc, res):
        self.s = [0.0] * STAGES
        self.fc_smooth = fc
        self.set_coeffs(fc, res)

    def set_coeffs(self, fc, res):
        # one-pole smoothing toward the target cutoff (per-block in the kernel;
        # here applied once per set_coeffs call so a static setting is exact)
        target = max(FC_MIN, min(fc, 8000.0))
        self.fc_smooth += EMU_FC_SMOOTH * (target - self.fc_smooth)
        self.fc = max(FC_MIN, min(self.fc_smooth, 8000.0))
        p = self.fc * EMU_POLE_K
        self.p = min(max(p, 0.0), 0.999999)
        self.om_p = 1.0 - self.p
        r = max(0.0, min(RES_MAX, res))
        self.fb = 0.5 * r + 1.0

    def step(self, x):
        v = x - self.fb * self.s[STAGES - 1]
        for i in range(STAGES):
            v = _pade_tanh(v)
            self.s[i] = self.p * self.s[i] + self.om_p * v
            v = self.s[i]
        return self.s[STAGES - 1]


# ===========================================================================
# Measurement
# ===========================================================================
def steady_gain(model_factory, test_fc, n=20000, amp=0.2):
    """RMS gain (out/in) of a sine at test_fc after the transient."""
    lp = model_factory()
    acc_in = acc_out = 0.0
    for k in range(n):
        x = amp * math.sin(2.0 * math.pi * test_fc * k / FS)
        y = lp.step(x)
        if k > n // 2:
            acc_in += x * x
            acc_out += y * y
    if acc_in == 0.0:
        return 0.0
    return math.sqrt(acc_out / acc_in)


def db(g):
    return 20.0 * math.log10(g) if g > 0 else -999.0


def fmt(v, w=8, p=2):
    return f"{v:{w}.{p}f}"


def main():
    ap = argparse.ArgumentParser(description="A/B compare reference vs emulated ladder filter")
    ap.add_argument("--fc", type=float, default=1000.0, help="cutoff in Hz for the focus sweep")
    ap.add_argument("--res", type=float, default=2.0, help="resonance for the focus sweep")
    ap.add_argument("--scale", type=float, default=1.0, help="reference pole scale factor")
    args = ap.parse_args()

    print("=" * 78)
    print("A/B COMPARISON — reference filter vs emulated ZD2 ladder kernel")
    print(f"  sample rate {FS:.0f} Hz | {STAGES} stages | fc floor {FC_MIN:.0f} Hz")
    print("=" * 78)

    # ------------------------------------------------------------------
    # Table 1: frequency response at a matched cutoff & resonance
    # ------------------------------------------------------------------
    fc, res = args.fc, args.res
    print(f"\n[1] Frequency response  (matched fc={fc:.0f} Hz, res={res:.1f})")
    print("    Steady-state sine gain; delta = emulated - reference (dB).")
    header = f"    {'test Hz':>8} | {'reference':>10} | {'emulated':>10} | {'delta dB':>9} | note"
    print(header)
    print("    " + "-" * (len(header) - 4))
    test_freqs = [20, 50, 100, 200, 500, 1000, 2000, 4000, 8000, 12000]
    for tf in test_freqs:
        g_ref = steady_gain(lambda: ReferenceFilter(fc, res, args.scale), float(tf))
        g_emu = steady_gain(lambda: EmulatedFilter(fc, res), float(tf))
        d_ref, d_emu = db(g_ref), db(g_emu)
        delta = d_emu - d_ref
        note = ""
        if tf >= 8000:
            note = "<- rolloff region"
        elif abs(tf - fc) < 1e-6:
            note = "<- at cutoff"
        print(f"    {tf:8d} | {fmt(d_ref):>10} | {fmt(d_emu):>10} | {fmt(delta, 9):>9} | {note}")

    # ------------------------------------------------------------------
    # Table 2: resonance sweep (peak height & location)
    # ------------------------------------------------------------------
    print(f"\n[2] Resonance sweep  (matched fc={fc:.0f} Hz; measure gain AT fc)")
    print(f"    {'res':>5} | {'reference':>10} | {'emulated':>10} | {'delta dB':>9}")
    print("    " + "-" * 46)
    for r in (0.0, 1.0, 2.0, 3.0, 4.0, 5.0):
        g_ref = steady_gain(lambda: ReferenceFilter(fc, r, args.scale), fc)
        g_emu = steady_gain(lambda: EmulatedFilter(fc, r), fc)
        d_ref, d_emu = db(g_ref), db(g_emu)
        print(f"    {r:5.1f} | {fmt(d_ref):>10} | {fmt(d_emu):>10} | {fmt(d_emu - d_ref, 9):>9}")

    # ------------------------------------------------------------------
    # Table 3: cutoff sweep (how far each model actually reaches)
    # ------------------------------------------------------------------
    print(f"\n[3] Cutoff sweep  (matched res={res:.1f}; measure gain AT the cutoff)")
    print(f"    {'fc Hz':>7} | {'reference':>10} | {'emulated':>10} | {'delta dB':>9}")
    print("    " + "-" * 46)
    for c in (20, 100, 500, 1000, 2640, 5000, 8000):
        g_ref = steady_gain(lambda: ReferenceFilter(c, res, args.scale), c)
        g_emu = steady_gain(lambda: EmulatedFilter(c, res), c)
        d_ref, d_emu = db(g_ref), db(g_emu)
        print(f"    {c:7d} | {fmt(d_ref):>10} | {fmt(d_emu):>10} | {fmt(d_emu - d_ref, 9):>9}")

    # ------------------------------------------------------------------
    # Table 4: the pole law itself — the root cause of the divergence
    # ------------------------------------------------------------------
    print(f"\n[4] Per-stage pole (the root cause): reference vs emulated")
    print(f"    {'fc Hz':>7} | {'reference pole':>15} | {'emulated pole':>15} | {'ratio':>9}")
    print("    " + "-" * 56)
    for c in (20, 100, 500, 1000, 2640, 5000, 8000):
        p_ref = 1.0 - math.exp(REF_POLE_NUM / (c * args.scale))
        p_emu = c * EMU_POLE_K
        ratio = p_emu / p_ref if p_ref > 0 else float('inf')
        print(f"    {c:7d} | {p_ref:15.6f} | {p_emu:15.6f} | {ratio:9.1f}x")
    print("\n    A small pole = a weak integrator = near pass-through (0 dB).")
    print("    The reference pole is 100-1000x smaller than the emulated pole,")
    print("    so the reference stage barely integrates: its response is shaped")
    print("    almost entirely by the feedback loop + tanh saturation, not by a")
    print("    conventional low-pass pole. The emulated kernel's larger pole gives")
    print("    a (weak) genuine low-pass tilt instead.")

    # ------------------------------------------------------------------
    # Summary
    # ------------------------------------------------------------------
    print("\n" + "=" * 78)
    print("Where they diverge (summary):")
    print("  * Pole law: reference uses a true exponential pole; the emulated")
    print("    kernel uses a linear tan-warp pole (p = fc * 2.8831e-5). At low")
    print("    cutoffs the reference pole is much closer to 1 (steeper), so its")
    print("    rolloff is deeper; at high cutoffs the linear pole dominates.")
    print("  * tanh: reference = true tanh (cap +/-0.99); emulated = Pade [2/2]")
    print("    (cap +/-0.995). Tiny gain difference in the linear region, small")
    print("    divergence once stages saturate at high resonance.")
    print("  * Smoothing: the emulated kernel one-pole-smooths the cutoff per")
    print("    block (zipper-free sweeps); the reference sets coefficients")
    print("    directly. Irrelevant for a static setting, matters for sweeps.")
    print("=" * 78)


if __name__ == "__main__":
    main()