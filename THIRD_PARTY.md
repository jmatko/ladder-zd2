# Third-party components

This project is licensed under the MIT License (see [LICENSE](LICENSE)).
It is a clean-room effect: the kernel (`effect/ladder.c`) is original code —
a standard 4-stage transistor-ladder low-pass with resonant feedback — and
no Zoom code is included. The Zoom ZD2 file format (its layout, chunk names,
and checksum scheme) is Zoom's own; only the format is described, not any
Zoom code.

## thammer/stomphacks — MIT (build dependency)

- Repo: <https://github.com/thammer/stomphacks>
- Copyright (c) 2026 Thomas Hammer (Waveformer)

The effect is compiled and packaged into `.ZD2`/`.ZIC` files with the
stomphacks toolchain (`tools/zd2_make_effect.py`), which is a **build-time
dependency**: it is cloned separately into `./stomphacks` (see README
"Building") and is **not** included in this repository. The manifests in
`effect/*.json` use stomphacks' manifest format, and the built artifacts in
`files/` were produced by stomphacks' packer.

Because stomphacks is MIT-licensed, using it to build and distribute the
artifacts here is permitted; its copyright notice is reproduced below so it
remains attached to anything derived from it.

MIT License, Copyright (c) 2026 Thomas Hammer (Waveformer):

> Permission is hereby granted, free of charge, to any person obtaining a
> copy of this software and associated documentation files (the
> "Software"), to deal in the Software without restriction, including
> without limitation the rights to use, copy, modify, merge, publish,
> distribute, sublicense, and/or sell copies of the Software, and to
> permit persons to whom the Software is furnished to do so, subject to the
> following conditions:
>
> The above copyright notice and this permission notice shall be included
> in all copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
> OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
> MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
> IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
> CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT
> OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR
> THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## Other references (no code included)

- The **TI C6000 compiler** (`cl6x`) is a build-time dependency, obtained
  from Texas Instruments under its own terms. It is not included in this
  repository.
- The effect implements the classic **transistor-ladder low-pass** topology
  (a 4-stage saturating ladder with a global feedback loop). This is a
  standard, widely documented analog filter circuit; the DSP here is an
  independent, clean-room implementation validated against
  `tools/prototype_ladder.py`. No third-party code is included.
- The pedal-side install protocol (uploading `.ZIC`/`.ZD2` and editing
  `FLST_SEQ.ZT2`) is the Zoom G-series file protocol, documented in the
  companion repo
  [jmatko/zoom-zt2-web](https://github.com/jmatko/zoom-zt2-web) (which
  reimplements the MIT-licensed mungewell/zoom-zt2 protocol).

## Zoom Corporation

Zoom, G3Xn, MS Plus, and related names are trademarks of Zoom Corporation.
This project contains no Zoom code.
