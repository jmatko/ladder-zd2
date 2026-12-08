#!/usr/bin/env python3
"""
prototype_ladder.py — clean-room design prototype for the ZD2 "ladder" filter.

Reference DSP for the C6000 kernel (effect/ladder.c). Implements a classic
4-stage transistor-ladder low-pass:

  * 4 cascaded one-pole integrator stages (~24 dB/octave rolloff).
  * Global negative feedback around the ladder; the feedback amount is the
    "Res" knob. Higher feedback builds a resonant peak at the cutoff and,
    past the stability edge, a self-oscillating sine — the classic ladder sound.
  * tanh saturation on each stage: the soft clipping of a BJT ladder, and what
    keeps the feedback stable even at high resonance.
  * Per-stage pole from a tan-warp of the cutoff.
  * One-pole smoothing on the cutoff so an expression pedal is zipper-free.

Standard published topology; nothing derived from any closed-source code.

    python3 tools/prototype_ladder.py     # prints Bode + resonance summary
"""
import math

FS = 44100.0
STAGES = 4
FC_MIN = 20.0          # Hz floor
FC_MAX = 8000.0        # Hz ceiling for the knob
RES_MAX = 5.0          # resonance knob 0..RES_MAX
FB_MAX = 10.0          # max feedback gain (tall peak + self-oscillation at top)
TANH_LIM = 3.0         # saturation range (tanh(3) ~ 0.995)


def pole_coeff(fc: float, fs: float = FS) -> float:
    """Per-stage one-pole decay pole from the cutoff.

    True one-pole low-pass pole p = exp(-2*pi*fc/fs). At fc=20 Hz p ~ 0.997
    (a deep, slow filter); at fc=8 kHz p ~ 0.32 (a bright, fast filter). The
    pole tracks the cutoff so the sweep is audible across the whole range --
    the correct musical cutoff law. Clamped into a stable range.
    """
    p = math.exp(-2.0 * math.pi * fc / fs)
    if p < 0.0:
        p = 0.0
    if p > 0.999999:
        p = 0.999999
    return p


def feedback(res: float) -> float:
    """Feedback gain from the resonance knob: fb = (FB_MAX-1)*res + 1.0.
    res in [0, RES_MAX] maps to fb in [1, FB_MAX]. Stronger feedback = a taller
    resonant peak at the cutoff and, near the top, sine-like self-oscillation."""
    r = max(0.0, min(RES_MAX, res)) / RES_MAX
    return (FB_MAX - 1.0) * r + 1.0


class Ladder:
    def __init__(self, fc: float = 1000.0, res: float = 1.0,
                 drive: float = 0.0, mix: float = 1.0):
        self.s = [0.0] * STAGES
        self.fc_smooth = fc
        self.set_coeffs(fc, res, drive, mix)

    def set_coeffs(self, fc: float, res: float, drive: float = 0.0,
                   mix: float = 1.0):
        self.p = pole_coeff(fc)
        self.fb = feedback(res)
        self.drive = 1.0 + 7.0 * drive   # 1..8 input gain
        self.mix = mix                   # 0..1 dry/wet

    def step(self, x: float) -> float:
        dry = x
        # global negative feedback: driven input minus fb * last-stage output
        v = dry * self.drive - self.fb * self.s[STAGES - 1]
        for i in range(STAGES):
            v = math.tanh(v)                                    # saturation
            self.s[i] = self.p * self.s[i] + (1.0 - self.p) * v  # one-pole
            v = self.s[i]                                       # -> next stage
        wet = self.s[STAGES - 1]
        return dry * (1.0 - self.mix) + wet * self.mix          # dry/wet blend


def measure_gain(fc, res, test_fc, n=20000):
    lp = Ladder(fc, res)
    acc_in = acc_out = 0.0
    for k in range(n):
        x = 0.2 * math.sin(2.0 * math.pi * test_fc * k / FS)
        y = lp.step(x)
        if k > n // 2:
            acc_in += x * x
            acc_out += y * y
    if acc_in == 0:
        return 0.0
    return math.sqrt(acc_out / acc_in)


if __name__ == "__main__":
    print("Ladder prototype — Bode summary (fc=1000, res=1)")
    for test in (50, 200, 500, 1000, 2000, 4000, 8000):
        g = measure_gain(1000.0, 1.0, float(test))
        db = 20 * math.log10(g) if g > 0 else -999
        print(f"  {test:6d} Hz : {g:8.4f}  ({db:7.2f} dB)")

    print("\nResonance peak (gain at cutoff, fc=1000):")
    for res in (0.0, 1.0, 2.0, 3.5, 5.0):
        g = measure_gain(1000.0, res, 1000.0)
        db = 20 * math.log10(g) if g > 0 else -999
        print(f"  res={res:4.1f} : gain@fc = {g:8.4f} ({db:7.2f} dB)")
