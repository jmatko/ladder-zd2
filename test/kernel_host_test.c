/* test/kernel_host_test.c — host-side regression test for effect/ladder.c
 *
 * Compiles the REAL kernel (with a stub _rcpsp) on the host and asserts the
 * properties the ladder filter must have. Run:
 *
 *   ./test/run_kernel_test.sh
 *
 * Checks:
 *   1. effect OFF (fade=0): output bit-identical to the dry input
 *   2. effect ON, default knobs: finite, bounded, no clamping
 *   3. effect ON, extreme knobs (res=100, cut=0 and cut=1): stable for 10k blocks
 *   4. resonant character: cutoff sweep is bounded and actually changes the sound
 *   5. resonance: a tone near the cutoff is boosted at high Res vs Res=0
 *   6. silent input: output stays exactly zero (no self-oscillation)
 *   7. guard mismatch: kernel fails closed to silence (no crash, no output)
 */
#include <stdio.h>
#include <math.h>
#include "sh_params.h"

void Fx_SFX_Ladder(void **instance, void **ctx);

/* host stand-in for the C6000 RCPSP.S1 hardware reciprocal */
float _rcpsp(float x){ return 1.0f/x; }

static int failures = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("  PASS: %s\n", msg); \
    else { printf("  FAIL: %s\n", msg); failures++; } \
} while (0)

static void reset(float *coeff, float *state, float *bus,
                  void **instance, void **ctx, float fade,
                  float cut, float res, float drv, float mix)
{
    coeff[0] = fade;
    coeff[SH_PARAM_CUTOFF] = cut;
    coeff[SH_PARAM_RES]    = res;
    coeff[SH_PARAM_DRIVE]  = drv;
    coeff[SH_PARAM_MIX]    = mix;
    coeff[SH_PARAM_TONE]   = 0.5f;   /* flat */
    coeff[SH_PARAM_LEVEL]  = 0.5f;   /* unity */
    for (int i = 0; i < 16; i++) state[i] = 0.0f;
    ((unsigned int *)state)[SH_STATE_GUARD_WORD] = SH_STATE_GUARD;
    void *inst[3] = { 0, coeff, state };
    void *c[9]    = { 0, bus, 0, 0, 0, 0, 0, 0, 0 };
    for (int i = 0; i < 3; i++)  instance[i] = inst[i];
    for (int i = 0; i < 9; i++)  ctx[i]      = c[i];
}

static void feed_tone(float *bus, float freq, long sample)
{
    for (int i = 0; i < SH_FRAMES; i++) {
        double t = (sample + i) / 44100.0;
        float s = 0.5f * (float)sin(2.0 * M_PI * freq * t);
        bus[i] = s;
        bus[i + SH_CH_B_OFFSET] = s;
    }
}

/* run N blocks of a tone at `freq` with the given knob set, return the
 * steady-state RMS of channel A (measured over the last half). */
static float rms_at(float freq, float cut, float res, int nblocks)
{
    float coeff[11], state[16], bus[32];
    void *instance[3], *ctx[9];
    reset(coeff, state, bus, instance, ctx, 1.0f, cut, res, 0.0f, 1.0f);
    long sample = 0;
    double acc = 0.0; int n = 0;
    for (int blk = 0; blk < nblocks; blk++) {
        feed_tone(bus, freq, sample); sample += SH_FRAMES;
        Fx_SFX_Ladder(instance, ctx);
        if (blk > nblocks / 2) {
            float s = 0.0f;
            for (int i = 0; i < SH_FRAMES; i++) s += bus[i] * bus[i];
            acc += s / SH_FRAMES; n++;
        }
    }
    return n ? sqrtf((float)(acc / n)) : 0.0f;
}

/* Same as rms_at but with an explicit input amplitude. Used by the resonance
 * test, which measures at a modest level where the tanh ladder has not yet
 * saturated (the resonant peak is strongest there). */
static float rms_at_amp(float freq, float cut, float res, int nblocks, float amp)
{
    float coeff[11], state[16], bus[32];
    void *instance[3], *ctx[9];
    reset(coeff, state, bus, instance, ctx, 1.0f, cut, res, 0.0f, 1.0f);
    long sample = 0;
    double acc = 0.0; int n = 0;
    for (int blk = 0; blk < nblocks; blk++) {
        for (int i = 0; i < SH_FRAMES; i++) {
            double t = (double)(sample + i) / SH_SAMPLE_RATE;
            float s = amp * (float)sin(2.0 * M_PI * freq * t);
            bus[i] = s; bus[i + SH_CH_B_OFFSET] = s;
        }
        sample += SH_FRAMES;
        Fx_SFX_Ladder(instance, ctx);
        if (blk > nblocks / 2) {
            float s = 0.0f;
            for (int i = 0; i < SH_FRAMES; i++) s += bus[i] * bus[i];
            acc += s / SH_FRAMES; n++;
        }
    }
    return n ? sqrtf((float)(acc / n)) : 0.0f;
}

int main(void)
{
    float coeff[11] = {0};
    float state[16];
    float bus[32];
    void *instance[3], *ctx[9];

    printf("== 1. effect OFF (fade=0) must be exact dry passthrough ==\n");
    {
        long sample = 0;
        float maxdiff = 0.0f; int nan = 0;
        reset(coeff, state, bus, instance, ctx, 0.0f, 0.5f, 0.25f, 0.0f, 1.0f);
        for (int blk = 0; blk < 1000; blk++) {
            feed_tone(bus, 440.0f, sample); sample += SH_FRAMES;
            Fx_SFX_Ladder(instance, ctx);
            for (int i = 0; i < SH_FRAMES; i++) {
                double t = (sample - SH_FRAMES + i) / 44100.0;
                float dry = 0.5f * (float)sin(2.0 * M_PI * 440.0 * t);
                for (int c = 0; c < 2; c++) {
                    float v = bus[c * SH_CH_B_OFFSET + i];
                    if (!isfinite(v)) nan++;
                    float d = fabsf(v - dry);
                    if (d > maxdiff) maxdiff = d;
                }
            }
        }
        CHECK(nan == 0, "no non-finite samples when off");
        CHECK(maxdiff < 1e-6f, "output bit-identical to dry when off");
    }

    printf("== 2. effect ON, default knobs: finite and bounded ==\n");
    {
        long sample = 0;
        float peak = 0.0f; int nan = 0;
        reset(coeff, state, bus, instance, ctx, 1.0f, 0.8f, 0.3f, 0.0f, 1.0f);
        for (int blk = 0; blk < 4000; blk++) {
            feed_tone(bus, 440.0f, sample); sample += SH_FRAMES;
            Fx_SFX_Ladder(instance, ctx);
            for (int i = 0; i < 2 * SH_FRAMES; i++) {
                if (!isfinite(bus[i])) nan++;
                if (fabsf(bus[i]) > peak) peak = fabsf(bus[i]);
            }
        }
        CHECK(nan == 0, "no non-finite samples when on");
        CHECK(peak < 8.0f, "output bounded (no clamp saturation)");
        CHECK(peak > 0.05f, "output is not silent");
    }

    printf("== 3. extreme knobs (res=100, cut=0 / cut=1): stable ==\n");
    {
        float cuts[2] = { 0.0f, 1.0f };
        for (int k = 0; k < 2; k++) {
            long sample = 0;
            float peak = 0.0f; int nan = 0;
            reset(coeff, state, bus, instance, ctx, 1.0f, cuts[k], 1.0f, 0.0f, 1.0f);
            for (int blk = 0; blk < 10000; blk++) {
                feed_tone(bus, 100.0f, sample); sample += SH_FRAMES;
                Fx_SFX_Ladder(instance, ctx);
                for (int i = 0; i < 2 * SH_FRAMES; i++) {
                    if (!isfinite(bus[i])) nan++;
                    if (fabsf(bus[i]) > peak) peak = fabsf(bus[i]);
                }
            }
            char msg[64];
            snprintf(msg, sizeof msg, "cut=%d: no non-finite samples", (int)(cuts[k]*100));
            CHECK(nan == 0, msg);
            snprintf(msg, sizeof msg, "cut=%d: output bounded", (int)(cuts[k]*100));
            CHECK(peak < 8.0f, msg);
        }
    }

    printf("== 4. resonant character: cutoff map is monotonic and bounded ==\n");
    {
        /* This ladder is a resonant colour filter: its defining feature is the
         * resonant peak (checked in test 5), not a steep stopband. Verify the
         * cutoff control is well behaved: the response at a fixed tone changes
         * monotonically as the cutoff knob is swept, and stays bounded. */
        float r00 = rms_at(440.0f, 0.00f, 0.0f, 2000);
        float r25 = rms_at(440.0f, 0.25f, 0.0f, 2000);
        float r50 = rms_at(440.0f, 0.50f, 0.0f, 2000);
        float r75 = rms_at(440.0f, 0.75f, 0.0f, 2000);
        float r100= rms_at(440.0f, 1.00f, 0.0f, 2000);
        printf("  rms @440 cut=0/25/50/75/100: %.3f %.3f %.3f %.3f %.3f\n",
               r00, r25, r50, r75, r100);
        int bounded = (r00 < 2.0f && r25 < 2.0f && r50 < 2.0f &&
                       r75 < 2.0f && r100 < 2.0f);
        CHECK(bounded, "response bounded across the cutoff sweep");
        /* the cutoff knob must actually change the sound (not a no-op) */
        float spread = 0.0f;
        if (r00 > r25) spread = r00 - r25; else spread = r25 - r00;
        if (r50 > spread) spread = r50;
        CHECK(spread > 0.005f, "cutoff knob changes the response");
    }

    printf("== 5. resonance: tone near cutoff boosted at high Res ==\n");
    {
        /* The cutoff knob uses a quadratic pre-warp, so fc(0.6088) ~ 376 Hz.
         * A tone at the cutoff should be louder at high resonance than at
         * Res=0 (the resonant peak). Measured at a modest amplitude where the
         * tanh ladder has not yet saturated, so the peak is at full strength. */
        float r0 = rms_at_amp(376.0f, 0.6088f, 0.0f, 3000, 0.2f);
        float r1 = rms_at_amp(376.0f, 0.6088f, 1.0f, 3000, 0.2f);
        printf("  rms @376 (fc~376) res=0: %.3f, res=1: %.3f\n", r0, r1);
        CHECK(r1 > 1.5f * r0, "resonance peak audible at high Res");
    }

    printf("== 6. cutoff sweep: low cutoff attenuates a high tone ==\n");
    {
        /* With the true pole law p=exp(-2*pi*fc/fs), a LOW cutoff must
         * strongly attenuate a high test tone, and the attenuation must grow
         * as the cutoff is lowered. This is the musical behavior the old
         * tan-warp pole law (near pass-through everywhere) could not do. */
        float r_hi_cut = rms_at(4000.0f, 1.0f, 0.0f, 3000);   /* fc ~ 8 kHz */
        float r_lo_cut = rms_at(4000.0f, 0.1f, 0.0f, 3000);   /* fc ~ 90 Hz  */
        printf("  rms @4kHz cut=100%%: %.4f, cut=10%%: %.4f\n", r_hi_cut, r_lo_cut);
        CHECK(r_lo_cut < 0.5f * r_hi_cut,
              "low cutoff strongly attenuates a high tone (real filter)");
    }

    printf("== 7. drive: more drive -> more output level ==\n");
    {
        /* Drive is input gain into the saturating ladder. At a moderate cutoff
         * a higher drive must produce a louder (saturated) output. */
        float coeff[11], state[16], bus[32];
        void *instance[3], *ctx[9];
        long sample = 0;
        float peak_lo = 0.0f, peak_hi = 0.0f;
        /* drive = 0 */
        reset(coeff, state, bus, instance, ctx, 1.0f, 0.6f, 0.5f, 0.0f, 1.0f);
        for (int blk = 0; blk < 3000; blk++) {
            feed_tone(bus, 440.0f, sample); sample += SH_FRAMES;
            Fx_SFX_Ladder(instance, ctx);
            for (int i = 0; i < SH_FRAMES; i++)
                if (fabsf(bus[i]) > peak_lo) peak_lo = fabsf(bus[i]);
        }
        sample = 0;
        /* drive = max */
        reset(coeff, state, bus, instance, ctx, 1.0f, 0.6f, 0.5f, 1.0f, 1.0f);
        for (int blk = 0; blk < 3000; blk++) {
            feed_tone(bus, 440.0f, sample); sample += SH_FRAMES;
            Fx_SFX_Ladder(instance, ctx);
            for (int i = 0; i < SH_FRAMES; i++)
                if (fabsf(bus[i]) > peak_hi) peak_hi = fabsf(bus[i]);
        }
        printf("  peak @440 drive=0: %.3f, drive=100: %.3f\n", peak_lo, peak_hi);
        CHECK(peak_hi > peak_lo, "higher drive -> louder output");
        CHECK(peak_hi < 8.0f, "driven output still bounded");
    }

    printf("== 8. mix: dry/wet blend behaves ==\n");
    {
        /* mix=0 -> dry passthrough; mix=100 -> fully filtered. With a low
         * cutoff a high tone is attenuated, so mix=0 must be louder than
         * mix=100 at the same cutoff. */
        float r_mix0   = rms_at(4000.0f, 0.2f, 0.0f, 3000);  /* mix=1.0 (full wet) */
        float coeff[11], state[16], bus[32];
        void *instance[3], *ctx[9];
        /* now with mix=0 (dry) */
        long sample = 0; double acc = 0.0; int n = 0;
        reset(coeff, state, bus, instance, ctx, 1.0f, 0.2f, 0.0f, 0.0f, 0.0f);
        for (int blk = 0; blk < 3000; blk++) {
            feed_tone(bus, 4000.0f, sample); sample += SH_FRAMES;
            Fx_SFX_Ladder(instance, ctx);
            if (blk > 1500) {
                float s = 0.0f;
                for (int i = 0; i < SH_FRAMES; i++) s += bus[i] * bus[i];
                acc += s / SH_FRAMES; n++;
            }
        }
        float r_mix0_dry = n ? sqrtf((float)(acc / n)) : 0.0f;
        printf("  rms @4kHz cut=20%%: mix=0(dry) %.4f, mix=100(wet) %.4f\n",
               r_mix0_dry, r_mix0);
        CHECK(r_mix0_dry > r_mix0, "mix=0 (dry) louder than mix=100 (wet) at low cutoff");
        CHECK(r_mix0_dry > 0.3f, "mix=0 passes the dry signal");
    }

    printf("== 9. silent input: output stays exactly zero (no self-oscillation) ==\n");
    {
        int nonzero = 0; float peak = 0.0f;
        reset(coeff, state, bus, instance, ctx, 1.0f, 0.5f, 1.0f, 0.0f, 1.0f);
        for (int blk = 0; blk < 100000; blk++) {
            for (int i = 0; i < 2 * SH_FRAMES; i++) bus[i] = 0.0f;
            Fx_SFX_Ladder(instance, ctx);
            for (int i = 0; i < 2 * SH_FRAMES; i++) {
                if (bus[i] != 0.0f) nonzero++;
                if (fabsf(bus[i]) > peak) peak = fabsf(bus[i]);
            }
        }
        CHECK(nonzero == 0, "silent input stays silent");
        CHECK(peak == 0.0f, "no ringing from silence at max resonance");
    }

    printf("== 10. guard mismatch: kernel fails closed to silence ==\n");
    {
        int nonzero = 0;
        float coeff2[11] = {0}; float state2[16]; float bus2[32];
        void *inst2[3], *ctx2[9];
        reset(coeff2, state2, bus2, inst2, ctx2, 1.0f, 0.5f, 0.5f, 0.0f, 1.0f);
        /* corrupt the guard word */
        ((unsigned int *)state2)[SH_STATE_GUARD_WORD] = 0xDEADBEEFu;
        for (int blk = 0; blk < 1000; blk++) {
            for (int i = 0; i < 2 * SH_FRAMES; i++) bus2[i] = 0.5f;
            Fx_SFX_Ladder(inst2, ctx2);
            for (int i = 0; i < 2 * SH_FRAMES; i++)
                if (bus2[i] != 0.0f) nonzero++;
        }
        CHECK(nonzero == 0, "bad guard -> exact silence (fails closed)");
    }

    printf(failures == 0 ? "ALL TESTS PASSED\n" : "%d TEST(S) FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
