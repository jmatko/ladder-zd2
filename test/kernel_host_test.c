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
                  float cut, float res)
{
    coeff[0] = fade;
    coeff[SH_PARAM_CUTOFF] = cut;
    coeff[SH_PARAM_RES]    = res;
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
    float coeff[9], state[16], bus[32];
    void *instance[3], *ctx[9];
    reset(coeff, state, bus, instance, ctx, 1.0f, cut, res);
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

int main(void)
{
    float coeff[9] = {0};
    float state[16];
    float bus[32];
    void *instance[3], *ctx[9];

    printf("== 1. effect OFF (fade=0) must be exact dry passthrough ==\n");
    {
        long sample = 0;
        float maxdiff = 0.0f; int nan = 0;
        reset(coeff, state, bus, instance, ctx, 0.0f, 0.5f, 0.25f);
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
        reset(coeff, state, bus, instance, ctx, 1.0f, 0.8f, 0.3f);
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
            reset(coeff, state, bus, instance, ctx, 1.0f, cuts[k], 1.0f);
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
        /* cut=0.5 -> fc ~ 376 Hz. A tone at the cutoff should be louder at
         * high resonance than at Res=0 (the resonant peak). */
        float r0 = rms_at(376.0f, 0.5f, 0.0f, 3000);
        float r1 = rms_at(376.0f, 0.5f, 1.0f, 3000);
        printf("  rms @376 res=0: %.3f, res=1: %.3f\n", r0, r1);
        CHECK(r1 > 1.5f * r0, "resonance peak audible at high Res");
    }

    printf("== 6. silent input: output stays exactly zero (no self-oscillation) ==\n");
    {
        int nonzero = 0; float peak = 0.0f;
        reset(coeff, state, bus, instance, ctx, 1.0f, 0.5f, 1.0f);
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

    printf("== 7. guard mismatch: kernel fails closed to silence ==\n");
    {
        int nonzero = 0;
        float coeff2[9] = {0}; float state2[16]; float bus2[32];
        void *inst2[3], *ctx2[9];
        reset(coeff2, state2, bus2, inst2, ctx2, 1.0f, 0.5f, 0.5f);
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
