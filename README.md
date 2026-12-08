# Ladder — Custom ZD2 Filter Effect

A custom ZD2 effect for the **Zoom G3Xn** (and MS Plus): a 4-stage
transistor-ladder low-pass filter in the classic analog ladder vein. Cutoff
is expression-pedal controllable, and a feedback (resonance) knob builds a
warm resonant peak that can be pushed toward self-oscillation.

Built with the [thammer/stomphacks](https://github.com/thammer/stomphacks)
clean-room toolchain (manifest + C kernel → `.ZD2` + `.ZIC`). The DSP is a
4-stage saturating ladder: four cascaded one-pole stages with tanh
saturation, wrapped in a global negative feedback loop. At low resonance it
colours the tone with a gentle low-pass; as resonance rises a peak builds
and the ladder can be driven into a sine-like self-oscillation.

## The effect (2 knobs)

| Knob   | Range  | Maps to |
|--------|--------|---------|
| Cutoff | 0..100 | low-pass cutoff ~20 Hz .. ~2.6 kHz (log, compressed low end). **Assign the expression pedal here.** |
| Res    | 0..100 | resonance (feedback). Higher = a resonant peak that can self-oscillate into a sine. |

## Repository layout

```
effect/     ladder.c (C6000 kernel) + manifest.msplus.json / manifest.g3xn.json
files/      built deliverables: files/g3xn/XXLAD2.ZD2, files/msplus/XXLAD2.ZD2 (+.ZIC)
build.sh        builds both targets with the stomphacks toolchain
test/       kernel_host_test.c (host-side DSP regression) + run_kernel_test.sh
notes/      design notes (00 overview → DSP + coefficient derivation)
tools/      prototype_ladder.py (Python DSP prototype), to_g3xn_format.py
```

## Building

Requires the stomphacks toolchain (see
[thammer/stomphacks](https://github.com/thammer/stomphacks)) and the TI C6000
compiler:

```sh
# 1. fetch stomphacks and symlink it in (or clone into ./stomphacks)
git clone https://github.com/thammer/stomphacks ../stomphacks
ln -s ../stomphacks ./stomphacks

# 2. build (TI CGT v7.2.x)
ZOOM_TI_CGT=/path/to/ti-cgt-c6000 bash build.sh

# 3. host-side DSP regression (gcc only, no toolchain needed)
./test/run_kernel_test.sh
```

Outputs: `files/g3xn/XXLAD2.ZD2` (stock G3Xn layout) and
`files/msplus/XXLAD2.ZD2` (MS Plus layout).

## Installing on a pedal

Installing an effect is a two-step file operation on the pedal's file
system: upload the `.ZD2`, then add the effect to `FLST_SEQ.ZT2` and
re-upload it. **No `.ZIC` is needed for the G3Xn** — stock G3Xn effects
(533/533) carry their icon inside the `.ZD2`'s own `ICON` chunk, and the
stock G3Xn library ships zero companion `.ZIC` files. (`.ZIC` companions
belong to the MS Plus family; the `files/msplus/` variant keeps one.)

The companion repo **[jmatko/zoom-zt2-web](https://github.com/jmatko/zoom-zt2-web)**
contains the WebMIDI implementation of that protocol (the upload/download
web UI) plus the raw-device Python tools used to develop it.

## License

MIT — see [LICENSE](LICENSE). The kernel is clean-room (no Zoom code);
the effect is built with the MIT-licensed
[thammer/stomphacks](https://github.com/thammer/stomphacks) toolchain
(build-time dependency, not included in this repo). Provenance and the
required copyright notices are recorded in
[THIRD_PARTY.md](THIRD_PARTY.md).
