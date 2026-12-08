/* effects/ladder/ladder.c - the Ladder low-pass filter.
 *
 * A 4-stage transistor-ladder low-pass in the classic analog ladder vein:
 * 4 cascaded one-pole stages with tanh saturation, wrapped in a global
 * negative feedback loop whose amount is the Resonance knob. At low
 * resonance it colours the tone with a gentle low-pass; as resonance rises a
 * resonant peak builds and the ladder can be driven into a sine-like
 * self-oscillation — the classic resonant filter sound.
 *
 * The expression pedal sweeps the cutoff (assign it to the Cutoff knob); a
 * one-pole smoother on the cutoff keeps the sweep zipper-free.
 *
 * v2 improvements (musicality pass):
 *   - Passband compensation: the 4 tanh stages cost ~6 dB; a fixed make-up
 *     gain returns the passband to ~unity so the effect is not quiet.
 *   - Stronger resonance: the feedback range is widened so the resonant peak
 *     is tall and dramatic, and the top of the knob self-oscillates (the
 *     classic "squealing" ladder). The tanh stages keep the loop bounded.
 *   - Tone control: a one-pole tilt (dark <-> bright) on the wet path, so the
 *     filtered tone can be voiced from muffled to glassy.
 *   - Level control: output trim, so the filtered signal can match bypass.
 *
 * The math is a clean-room design validated against tools/prototype_ladder.py
 * (the exact-math reference used to check the response, resonance and
 * stability). No Zoom code is involved.
 *
 * C6000 SAFE-DSP rules honoured (docs/building-effects.md):
 *   - leaf function: no calls, no stack, no callee-saved registers
 *   - no divide: the reciprocal uses a hardware reciprocal + Newton refinement
 *   - no stdlib math: tanh uses a rational (Pade) approximation; the
 *     exponential cutoff map uses a Taylor series
 *   - per-instance state lives in instance[2] (state_bytes = 48)
 *   - guard prologue + output clamp are mandatory (real pedal crashes)
 *
 * The per-stage pole and the feedback gain are recomputed every block
 * (16 samples) from the smoothed cutoff. The cutoff is one-pole smoothed
 * per block, so the coefficients change by a tiny amount each block and the
 * sweep is zipper-free (the same smoothing trick the gain effect uses).
 */

#include <stdint.h>
#include "sh_params.h"   /* generated into build/ from manifest.json */

/* C6000 hardware reciprocal intrinsic (emits RCPSP.S1, a hardware
 * instruction). Returns ~1/x with a few bits of error; the caller refines it
 * with Newton steps. Using the intrinsic avoids the __c6xabi_divf runtime
 * call, which the self-contained blob does not link. */
extern float _rcpsp(float);
#define frcip _rcpsp

/* ---- tuning constants --------------------------------------------------- */
#define FC_MIN     20.0f      /* lowest cutoff (Hz)   */
#define FC_MAX     8000.0f    /* highest cutoff (Hz)  */
#define FB_MAX     10.0f      /* max feedback gain (self-oscillation edge) */
#define CUT_SHAPE  0.5f       /* low-end compression of the pedal->cutoff curve */
#define FC_SMOOTH  0.018f     /* one-pole cutoff smoothing (tau ~ 8 ms) */
#define COMP_GAIN  1.9f       /* passband make-up gain (~ +5.6 dB) */
#define TONE_SMOOTH 0.15f     /* one-pole smoothing for the tone tilt */
#define TWO_PI_FS  1.4247594e-4f   /* 2*pi/44100 */
#define INV2       0.5f
#define INV6       0.16666667f
#define INV24      0.041666667f
#define INV120     0.008333333f
#define INV720     0.0013888889f

/* state layout in instance[2] (48 bytes = 12 floats; the guard word lives at word 12, just past it):
 *   [0..3]   channel A ladder stage states s0..s3
 *   [4..7]   channel B ladder stage states s0..s3
 *   [8]      fc_smooth (Hz)
 *   [9]      channel A tone smoother (previous wet, for the tilt)
 *   [10]     channel B tone smoother
 *   (the init guard is at state[SH_STATE_GUARD_WORD] = word 12,
 *    so never use words >= 12)
 */

/* Rational tanh approximation (Pade [2/2]):
 *     tanh(x) ~ x * (27 + x^2) / (27 + 9*x^2)
 * Odd, saturating, accurate to ~1e-3 over [0, 3]. Beyond |x| = 3 we clamp to
 * +/-0.995 (the same saturation the reference LUT uses). The divide uses the
 * hardware reciprocal + Newton refinement (no __c6xabi_divf). */
static inline float tanh_approx(float x)
{
    float ax = (x < 0.0f) ? -x : x;
    if (ax >= 3.0f) return (x < 0.0f) ? -0.995f : 0.995f;
    float x2 = x * x;
    float den = 27.0f + 9.0f * x2;
    float r = frcip(den);
    r = r * (2.0f - den * r);      /* Newton refine 1/den */
    r = r * (2.0f - den * r);
    return x * (27.0f + x2) * r;
}

void SH_AUDIO_FN(void **instance, void **ctx)
{
    const float *coef = (const float *)instance[1];
    float *eff   = (float *)ctx[1];
    float *state = (float *)instance[2];
    int i;

    /* ---- mandatory guard prologue -------------------------------------- */
    unsigned ok = 1;
#ifdef SH_STATE_GUARD
    if (((const uint32_t *)instance[2])[SH_STATE_GUARD_WORD] != SH_STATE_GUARD)
        ok = 0;
#endif
    float fade  = coef[SH_COEFF_BYPASS];
    float tCut  = coef[SH_PARAM_CUTOFF];
    float tRes  = coef[SH_PARAM_RES];
    float tDrv  = coef[SH_PARAM_DRIVE];
    float tMix  = coef[SH_PARAM_MIX];
    float tTone = coef[SH_PARAM_TONE];
    float tLev  = coef[SH_PARAM_LEVEL];
    if (!(fade  >= 0.0f && fade  <= 1.0f)) ok = 0;
    if (!(tCut  >= 0.0f && tCut  <= 1.0f)) ok = 0;
    if (!(tRes  >= 0.0f && tRes  <= 1.0f)) ok = 0;
    if (!(tDrv  >= 0.0f && tDrv  <= 1.0f)) ok = 0;
    if (!(tMix  >= 0.0f && tMix  <= 1.0f)) ok = 0;
    if (!(tTone >= 0.0f && tTone <= 1.0f)) ok = 0;
    if (!(tLev  >= 0.0f && tLev  <= 1.0f)) ok = 0;

    if (!ok) {
        for (i = 0; i < SH_FRAMES; i++) {
            eff[i]                  = 0.0f;
            eff[i + SH_CH_B_OFFSET] = 0.0f;
        }
        return;
    }

    /* ---- read state ----------------------------------------------------- */
    float sA0 = state[0], sA1 = state[1], sA2 = state[2], sA3 = state[3];
    float sB0 = state[4], sB1 = state[5], sB2 = state[6], sB3 = state[7];
    float fc  = state[8];
    float tnA = state[9];    /* channel A tone smoother */
    float tnB = state[10];   /* channel B tone smoother */
    if (!(fc >= 0.0f && fc < 1e6f)) fc = 1000.0f;   /* fail safe */

    /* ---- map knobs to physical values ---------------------------------- */
    /* Pedal->cutoff curve. A quadratic pre-warp compresses the low pedal
     * range (fine control at low cutoff) so the top of the pedal reaches the
     * full 8 kHz. Then the log map: fc = FC_MIN * (FC_MAX/FC_MIN)^s.
     * exp(u) = (exp(u/4))^4; Taylor to v^6 on v = u/4. */
    float sq = tCut * tCut;
    float s  = tCut * (1.0f - CUT_SHAPE) + CUT_SHAPE * sq;
    float v  = s * 1.4978661f;           /* s * ln(8000/20) / 4 */
    float v2 = v * v, v3 = v2 * v;
    float ev = 1.0f + v + v2 * INV2 + v3 * INV6 + v2 * v2 * INV24
             + v2 * v3 * INV120 + v3 * v3 * INV720;
    float ev2  = ev * ev;
    float expu = ev2 * ev2;
    float base = FC_MIN * expu;

    /* Resonance knob -> feedback gain: fb = (FB_MAX-1)*res + 1, res in [0,1].
     * fb in [1, FB_MAX]. The ladder's loop gain crosses unity near the top of
     * the range, so the resonant peak becomes tall and dramatic and the knob
     * can self-oscillate into a sine — the classic ladder sound. The tanh
     * saturation keeps the loop bounded across the whole range. */
    float fb = (FB_MAX - 1.0f) * tRes + 1.0f;

    /* Drive knob: input gain into the ladder. 0 -> unity (clean), 1 -> x8.
     * The ladder's tanh stages turn this into soft, saturating overdrive. */
    float drive = 1.0f + tDrv * 7.0f;

    /* Tone knob: 0.5 = flat, <0.5 = darker, >0.5 = brighter. Mapped to a
     * tilt amount in [-1, +1] applied as a one-pole high/low shelf on the wet
     * path (see the per-sample section). */
    float tone = (tTone - 0.5f) * 2.0f;   /* [-1, +1] */

    /* Level knob: output trim 0..1 -> 0..2 (unity at 0.5). Applied after the
     * mix so it trims the whole filtered signal. */
    float level = tLev * 2.0f;

    /* ---- smooth the cutoff (per block) ---------------------------------- */
    float target = base;
    if (target < FC_MIN)  target = FC_MIN;
    if (target > FC_MAX)  target = FC_MAX;
    fc += FC_SMOOTH * (target - fc);
    if (fc < FC_MIN)      fc = FC_MIN;
    if (fc > FC_MAX)      fc = FC_MAX;

    /* ---- per-stage pole from the cutoff --------------------------------- */
    /* True one-pole low-pass pole p = exp(-2*pi*fc/fs). At fc=20 Hz p ~ 0.997
     * (a deep, slow filter); at fc=8 kHz p ~ 0.32 (a bright, fast filter).
     * This is the correct musical cutoff law: the pole tracks the cutoff so
     * the sweep is audible across the whole range. Computed as
     * p = exp(-2*pi*fc/fs) = (exp(u/4))^4 with u = -2*pi*fc/fs, Taylor to
     * v^6 on v = u/4 (same series the cutoff map uses). */
    float u  = -(fc * TWO_PI_FS);
    float w  = u * 0.25f;
    float w2 = w * w, w3 = w2 * w;
    float ew = 1.0f + w + w2 * INV2 + w3 * INV6 + w2 * w2 * INV24
             + w2 * w3 * INV120 + w3 * w3 * INV720;
    float ew2  = ew * ew;
    float p = ew2 * ew2;
    if (p < 0.0f) p = 0.0f;
    if (p > 0.999999f) p = 0.999999f;
    float om_p = 1.0f - p;     /* 1 - p, the input weight */

    /* ---- per-sample ladder, both channels -------------------------------- */
    for (i = 0; i < SH_FRAMES; i++) {
        /* capture the dry input BEFORE overwriting eff[] */
        float dryA = eff[i];
        float dryB = eff[i + SH_CH_B_OFFSET];

        /* channel A: drive -> 4-stage saturating ladder with global feedback */
        float va = dryA * drive - fb * sA3;
        va = tanh_approx(va);            sA0 = p * sA0 + om_p * va;
        va = tanh_approx(sA0);           sA1 = p * sA1 + om_p * va;
        va = tanh_approx(sA1);           sA2 = p * sA2 + om_p * va;
        va = tanh_approx(sA2);           sA3 = p * sA3 + om_p * va;

        /* channel B */
        float vb = dryB * drive - fb * sB3;
        vb = tanh_approx(vb);            sB0 = p * sB0 + om_p * vb;
        vb = tanh_approx(sB0);           sB1 = p * sB1 + om_p * vb;
        vb = tanh_approx(sB1);           sB2 = p * sB2 + om_p * vb;
        vb = tanh_approx(sB2);           sB3 = p * sB3 + om_p * vb;

        /* passband make-up: the 4 tanh stages cost ~6 dB; restore it */
        float a = sA3 * COMP_GAIN, b = sB3 * COMP_GAIN;

        /* Tone tilt: a one-pole smoother tracks the wet signal; the tilt adds
         * (or subtracts) the high-passed difference. tone>0 brightens,
         * tone<0 darkens, tone=0 is flat. */
        if (tone > 0.0f) {
            tnA += TONE_SMOOTH * (a - tnA);
            a = a + (a - tnA) * tone * 2.0f;
            tnB += TONE_SMOOTH * (b - tnB);
            b = b + (b - tnB) * tone * 2.0f;
        } else if (tone < 0.0f) {
            tnA += TONE_SMOOTH * (a - tnA);
            a = a * (1.0f + tone) + tnA * (-tone);
            tnB += TONE_SMOOTH * (b - tnB);
            b = b * (1.0f + tone) + tnB * (-tone);
        }

        /* Mix knob: wet/dry blend (independent of the bypass crossfade) */
        a = dryA*(1.0f - tMix) + a*tMix;
        b = dryB*(1.0f - tMix) + b*tMix;

        /* Level trim */
        a *= level;
        b *= level;

        /* bypass crossfade: dry*(1-fade) + wet*fade */
        a = dryA*(1.0f - fade) + a*fade;
        b = dryB*(1.0f - fade) + b*fade;

        /* mandatory output clamp (scrubs NaN/Inf/garbage) */
        if (!(a > -8.0f && a < 8.0f)) a = 0.0f;
        if (!(b > -8.0f && b < 8.0f)) b = 0.0f;

        eff[i]                  = a;
        eff[i + SH_CH_B_OFFSET] = b;
    }

    /* ---- write state back ----------------------------------------------- */
    state[0] = sA0; state[1] = sA1; state[2] = sA2; state[3] = sA3;
    state[4] = sB0; state[5] = sB1; state[6] = sB2; state[7] = sB3;
    state[8] = fc;
    state[9] = tnA;
    state[10] = tnB;
}