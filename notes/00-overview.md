# Ladder — design notes

## What this effect is

A 4-stage transistor-ladder low-pass filter (the classic transistor-ladder
topology) implemented as a clean-room
C6000 leaf kernel for the Zoom ZD2 / G3Xn effect format.

Signal flow per sample (per channel):

```
v = x - fb * s3            // global negative feedback from the last stage
v = tanh(v)                // saturate before the first stage
s0 = p*s0 + (1-p)*v ; v = s0
s1 = p*s1 + (1-p)*v ; v = s1
s2 = p*s2 + (1-p)*v ; v = s2
s3 = p*s3 + (1-p)*v ; v = s3   // output
```

- `p` is the per-stage one-pole pole, derived from the (smoothed) cutoff.
- `fb = 0.5 * res + 1.0` is the feedback gain set by the Resonance knob
  (`res` in `[0, 5]`, so `fb` in `[1, 3.5]`).
- `tanh` is a Padé [2/2] rational approximation (odd, saturating), clamped to
  ±0.995 beyond |x| = 3.

## Character

This is a **resonant colour filter**, not a steep synthesizer low-pass:

- At low resonance the passband is nearly flat and the response changes
  gently with the cutoff (a mild low-pass tilt).
- As resonance rises a resonant peak builds; pushing the feedback hard drives
  the ladder toward a sine-like self-oscillation.

The cutoff control maps the knob 0..1 onto roughly 20 Hz .. 2.6 kHz on a
compressed logarithmic curve (a quadratic pre-warp compresses the low end so
the pedal gives fine control down low). The cutoff is one-pole smoothed per
block so expression-pedal sweeps are zipper-free.

## Coefficient derivation

The per-stage pole uses the same tan-warp form as the reference coefficient
scheme: `w = (fc * 2/pi) / fs`, and the stage pole is `p = 2*w` (clamped to
`(0, 0.999999]`). `2*(2/pi)/fs = 4/(pi*44100) = 2.8831e-5`, so
`p = fc * 2.8831e-5`.

## C6000 safe-DSP constraints

- leaf function: no calls, no stack, no callee-saved registers
- no divide: the reciprocal uses the hardware `_rcpsp` intrinsic + Newton
  refinement (avoids the `__c6xabi_divf` runtime call)
- no stdlib math: tanh is a rational approximation; the exponential cutoff map
  uses a Taylor series (`exp(u) = (exp(u/4))^4`)
- per-instance state lives in `instance[2]` (`state_bytes = 48`):
  `[0..3]` channel-A stage states, `[4..7]` channel-B stage states,
  `[8]` smoothed cutoff; the init guard word sits at word 12
- guard prologue + output clamp are mandatory (a real pedal crashes otherwise)

## Validation

`tools/prototype_ladder.py` is the exact-math Python reference used to check
the response, resonance and stability. `test/kernel_host_test.c` compiles the
REAL kernel on the host (with a stubbed `_rcpsp`) and asserts:

1. effect OFF is bit-identical dry passthrough
2. effect ON with default knobs is finite and bounded
3. extreme knobs (res max, cut min/max) stay stable for 10k blocks
4. the cutoff sweep is bounded and actually changes the sound
5. a tone near the cutoff is boosted at high resonance vs resonance = 0
6. silent input stays exactly zero (no self-oscillation from silence)
7. a guard mismatch fails closed to silence

Run with `./test/run_kernel_test.sh` (needs only gcc + libm).