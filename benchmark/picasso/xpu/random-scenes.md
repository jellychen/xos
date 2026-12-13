# Reproducible CPU and XPU scene comparisons

Build the standalone Picasso tests with XPU and a native device backend enabled.
Enable `picasso_fonts` and `picasso_svg` for the complete set of drawing recipes.
The comparison uses the active Picasso CPU renderer as its reference. It requires
no external font, image or Skia library.

```sh
xmake build picasso-xpu-scenes
xmake run picasso-xpu-scenes --exact
xmake run picasso-xpu-scenes --seed 34 --count 1 --trace --capture /tmp/picasso-34
xmake run picasso-xpu-scenes --seed 34 --count 1 --isolated
xmake run picasso-xpu-scenes --seed 1000 --count 2000 --exact
```

The default seed range is 0 through 999. A fresh MT19937 engine supplies the
premultiplied sprite and eight balanced operations for each seed. Both canvases
survive across frames to exercise cache replacement. The first operation uses
source-over geometry. The fifth uses a layer. Other steps can exercise any of
the 29 operators on each canvas independently. A recipe that
ignores paint, such as a region clear, also ignores its selected blend.

The operations cover rectangles, paths, stroke, combined fill and stroke, binary
path operations, region fill and clear, images, snapshots, masks, whole-clip
paint, foreground layers, backdrop layers, nested groups, shadows, recorded
pictures, SVG and text. Styles vary dashed caps and joins, winding rules, coverage,
opacity, gradient and pattern transforms, filtering, extension, independent blur
axes, edge treatment and color matrices. The shadow recipe binds its
effects to paint so that the selected canvas evaluates the complete sequence.
An unsupported device draw counts as a failure and identifies the seed.

## Complex compositions

```sh
xmake run picasso-xpu-scenes --complex --seed 3000 --count 1000
xmake run picasso-xpu-scenes --complex --seed 3000 --count 1000 --trace --exact
xmake run picasso-xpu-scenes --complex --seed 3000 --count 256 --isolated --exact
xmake run picasso-xpu-scenes --complex --seed 4434 --count 1 --trace --exact
```

Complex scenes retain the first eight operations of a normal seed. The next
eight draw a filtered image and mask, replay a filtered recording, composite
nested groups, apply a binary clip, convert a region to a path, replay text
and draw multiple contours. Sixteen further operations sample the extended
set of 26 recipes. Seed 4434 exercises a translated half-coverage tie at
step 29. The [smoke matrix](smoke.md) separately checks individual modes
that random sequences can obscure with later draws.

## Diagnosing a seed

Normal mode reads the entire 137 × 97 target after the last operation. The
`kind` column identifies that operation. Use `--trace` to read all 8 or 32 steps
in order. Use `--isolated` to restore the previous CPU pixels to the device
before the next step. A mismatch limited to normal mode can indicate a batching
issue. A mismatch that vanishes in isolation can have originated earlier.

CSV goes to standard output. Diagnostics and totals go to standard error.
The test compares every byte of every pixel. Hashes help identify duplicate
results and compare replays. The normal limit is one level per channel.
`--exact` requires identical premultiplied bytes. Exit codes are 0 for a pass,
1 for a rendering failure or excess difference and 2 for a setup or I/O error.

| Field | Meaning |
| --- | --- |
| seed, step | Independent seed and zero-based operation index |
| kind | Drawing operation at the readback point |
| source | 0 linear, 1 radial, 2 conic, 3 pattern, 4–7 solid |
| clip | 0 region, 1 curve, 2 both, 3 integer rectangle, 4–7 unrestricted |
| transform | 0–1 identity, 2 integer shift, 3 fractional shift, 4 scale, 5 reflection, 6 shear |
| blend, aa, rule | BlendOperator value, gray coverage flag and FillRule value |
| changed, over1, over16 | Pixel counts above 0, 1 and 16 levels in at least one channel |
| peak, sum | Maximum and sum of per-pixel maximum absolute channel differences |
| x, y | First maximum location when peak is positive |
| cpu, gpu | Rolling 64-bit fingerprints of native ARGB words |

`--capture DIR` saves two tightly packed native ARGB32 files per readback.
The names include the seed, step and renderer. On little-endian hosts each
pixel occupies four bytes in BGRA order. Limit captures to a small seed range.
Each frame pair consumes 106,312 bytes. A traced seed consumes 850,496 bytes
in normal mode or 3,401,984 bytes in complex mode.

The separate [triangle](triangulation.md) and [effect](effects.md) suites compare
against external implementations. Exact agreement here only establishes
agreement between the two Picasso outputs on the tested inputs and device.
