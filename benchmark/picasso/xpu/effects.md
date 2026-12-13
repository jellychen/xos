# Layer effect conformance

Run the dispatch test on any build host with XPU enabled. It links the real
selector with two device factories that fail on purpose. Automatic and
explicit selections must preserve the original error after one attempt.
Disabled APIs must fail before either factory runs. A successful run prints
`backend_selection=5 retries=0`. This test needs no GPU driver.

```sh
xmake build picasso-xpu-selection-tests
xmake run picasso-xpu-selection-tests
```

The standalone pixel tests compare Picasso CPU with the selected device. On macOS, run
the same suite with an externally owned Metal queue to exercise borrowed resources.

```sh
xmake build picasso-xpu-tests
xmake run picasso-xpu-tests
xmake build picasso-xpu-metal-host
xmake run picasso-xpu-metal-host
```

The effect cases use a 263 × 137 target, fixed random premultiplied pixels and tile sizes
that leave incomplete threadgroups. They exercise individual axes, transparency and clamp
extension, near-limit radii, foreground and background combinations, channel remapping,
saturation, nested layers, shadow images and all 29 blend operators. The suite reads
the entire frame including pixels outside the crop. Unblended filtered sources and
channel selections require exact bytes. Composited cases allow one unit of channel
rounding. Other path coverage tests have separate limits.

The shared motion sweep compares all bytes of a 389 × 279 attachment for 163
restores. It checks five kernels at seven positions with three operators, then
all 29 operators with and without an alpha-generating matrix. The layer crop
extends beyond the nonzero filtered pixels. Transparent areas inside the crop
must still participate in composition. Eight more batches each queue twelve
overlapping restores before readback, changing colors, order and kernel
support while earlier draws remain visible. Build again with
`--picasso_coverage_cache=n` to exercise the same cases without reuse.

The backdrop sweep alternates empty, inline and previously submitted child
passes for 174 restores. It checks all 29 blend modes, partial opacity, a
zero-radius backdrop and a matrix that introduces alpha. A further 24
empty restores check large clipped backdrops on both interior crops and
physical edges, with partial and full opacity. Another 210
comparisons sweep sigma from 2 through 28 in quarter-pixel increments with
both transparent and clamped edges. Each comparison checks every channel
against CPU output with zero tolerance on each device, including both Metal
queue configurations.

## Shared device checks

Build the host target for each enabled SDK. Use `picasso-xpu-gles-host` with
EGL, `picasso-xpu-vulkan-host` with a compute-capable graphics queue,
`picasso-xpu-metal-host` on Apple platforms and `picasso-xpu-d3d12-host`
on Windows. The host supplies the context and retains its native objects
until the canvas is destroyed. For example, run the Vulkan checks with

```sh
xmake build picasso-xpu-vulkan-host
PICASSO_TEST_SCOPE=shared xmake run picasso-xpu-vulkan-host
xmake run picasso-xpu-vulkan-host
```

The shared run compares against CPU pixels for 96 aligned sources and
232 cases each for layers, sampled images or masks, and solid paints.
All 29 operators run on every backend. The first 15 require identical
bytes. The remaining artistic modes permit a one-unit channel difference
in these three sweeps. The suite also checks 60 filter combinations,
a clipped region clear, nested layers, 163 cropped halos, 96 queued
restores, 174 backdrop changes, 210 blur windows and 1,152 binary
viewports from the Skia fixture. A successful run prints `scope=shared`.

Each external host first creates five pairs of differently sized canvases
on the same device. The second canvas must reuse the compiled pipeline set.
The test clears the cache with both targets live, draws through a filtered
layer and checks both readbacks. The reported medians cover construction
only. The driver may already have cached native shader code. The GLES host
also counts driver link calls for three targets and their child layers,
rejects a change of resolver and rebinds after eviction.

Two additional sweeps require exact bytes. The 50 rectangle cases cover
1, 32, 33, 64 and 65 draws with shared or distinct boundaries for five
pairs of horizontal and vertical kernels. These include combined box
windows of widths 4, 5 and 6, sliding averages and reduced layers. The 40 layer
sampling cases cover odd dimensions, transparent and clamped edges, four
color adjustments, partial alpha and the four reduction factors.

Use `PICASSO_TEST_SCOPE=paint` to isolate the sampled-source scene, 54
transformed paint cases and 64 ordered image effect chains. These also
run in the shared and full suites. They cover repeated gradient positions,
both interpolation modes, inverse transforms, reflected images, nearest
and bilinear pattern taps, and mask tints. Chains contain one to eight
stages, including zero-radius and fractional shadows. The CPU applies the
chain before drawing the reference. The device receives the original image
and an immutable sequence, with no intermediate readback.

Leave the variable unset for the full test. It additionally runs 254 layer
effects and 108 image filters. Use `PICASSO_TEST_SCOPE=filters` to run just
the 254 layer effects. An unsupported operation fails the full run.
Record the native driver and adapter alongside the result. A software
Vulkan driver can validate shader output but cannot establish hardware
throughput.

## Compare with Skia

The optional macOS target uses the release m144 checkout configured through
`picasso_xpu_reference`. Its Graphite adapter belongs to the reference test only.
Picasso itself has no link to those libraries.

```sh
xmake build picasso-xpu-comparison
xmake run picasso-xpu-comparison --effects
xmake run picasso-xpu-comparison --vary-effects
xmake run picasso-xpu-comparison --require-pixels
xmake run picasso-xpu-comparison --effects --require-3x
xmake run picasso-xpu-comparison --capture-effects /tmp/picasso-effect-frames
```

The default comparison includes effects, regions, paths and rectangles. Selecting
`--regions` or `--effects` limits the run. An effect comparison rejects different
Picasso CPU and Metal frames. The four color-only scenes must also match both Skia
references exactly. Gaussian and shadow differences against Skia are reported
separately because the kernels use different support and rounding.

Use `--require-pixels` to fail on any Skia frame with a channel difference
above one, including blur and shadow frames. The `--require-3x` gate includes
this check. Cairo measurements remain informational. See the
[Skia smoke matrix](smoke.md#compare-the-matrix-with-skia-m144) for the
per-operator, geometry, image and layer checks.

Layer tests draw 48 moving rectangles at 1280 × 720. The test rotates execution
order, discards three frames and reports the median of the next eleven. GPU timing
includes queue completion. The ratio divides Skia time by Picasso time on the same
kind of target. The optional speed gate fails if any measured ratio falls below three.

Capture mode saves four gzip streams per scene outside the measured interval. Each
file contains 720 top-down rows of 1280 premultiplied BGRA pixels with no padding.
Names combine the scene with `picasso-cpu`, `picasso-metal`, `skia-cpu` or `skia-gpu`
and end in `.bgra.gz`. The pixel counters compare the original bytes before display
conversion. The peak is the largest absolute channel difference. A pixel contributes
to `over16` once when any channel differs by more than 16.

The translation workload can reuse unchanged interior content. The
`--vary-effects` workload changes positions and colors to exercise invalidation.
The `shadow-integer` and `shadow-fractional` cases give both APIs identical
unfiltered image bytes before timing. The offsets are (7, 5) and (7.5, 5.25).
Each device uploads the source and executes the shadow and compositing work
within its timed interval. A blank Skia reference for a nonempty frame fails
the run. Earlier shadow measurements used different workloads.

## What runs on the device

A device canvas retains its backend for its lifetime. Automatic selection
resolves a single factory before initialization. Driver errors propagate to
the caller. The host prepares geometry,
including contour coverage and triangle strips, and uploads source images.
The device owns the render targets and performs sampling, filtering and blending.
Nested layers use private attachments. Explicit readback returns the root target.
Unsupported operations raise `Xpu::UnsupportedOperation`. An unavailable filter
does not trigger a software render or a full-frame upload.

Metal uses a compact prefix scan for small box windows and a portable scan for
combined radii up to 192 pixels. Direct Gaussian coefficients support a radius
up to 128. A zero-radius backdrop still groups the foreground with the existing
pixels before applying opacity. Ordered image operations quantize each stage
before the next one. A fractional shadow interpolates the already tinted samples.
Programmable paints and general matrices require the framebuffer fetch pipeline.

For an isolated wide, two-axis fast blur, the CPU and all four adapters
select a common power-of-two reduction. Each step halves both dimensions,
keeps any partial boundary block and rounds ties down. A separable Gaussian
operates on the reduced image. Reconstruction samples the original pixel
centers before applying group effects. Metal folds reconstruction into the
restore fragment. The other adapters use their device pattern samplers.
Downsampling changes the sampling phase under translation, so these draws
skip the translation cache. Exact quality stays on the full pixel grid.

Metal retains one full-resolution filtered plane for an inline stream of pixel-aligned
rectangles over transparent black. Its bounds include the full convolution
support before clipping, with transparent samples outside the child. A hit
requires a completed producer, identical ordered geometry after translation,
matching colors and identical kernels. A hit skips the child render, packing
and convolution. The parent still applies the current crop, color adjustment,
opacity and blend operation. The retained output is limited to 8 MiB.

An opaque, fully covered stream with an opacity-preserving pointwise
adjustment may draw directly into an equally sized parent. A partial clip,
translucent sample or change in group opacity retains the isolated pass.

The first active SIMD axis can read a private attachment directly, including
a signed origin and transparent padding. A later axis always reads the
intermediate buffer. On devices with framebuffer fetch, the backdrop restore
can read the original parent pixel from the attachment. A pending transparent
clear with no draws needs no child render or capture. The restore still
applies any color matrix, blend operator and opacity to that transparent input.

## Measure dynamic blur

```sh
xmake run picasso-xpu-comparison --profile-blur
xmake run picasso-xpu-comparison --profile-blur-batch
```

The first command waits for each frame. The second waits after every eight
submissions. Both report per-frame median and 95th percentile elapsed time
over 31 samples after six warmup samples. Each frame changes the position
and color of the 48 rectangles. The final frame of each sequence is checked
byte for byte against a separate CPU draw outside the timed interval.
Axis values 1, 2 and 3 select horizontal, vertical and two-axis content
filtering. Value 4 selects a two-axis clamped backdrop with an empty foreground.
Sigma zero measures the unfiltered layer. These measurements include host
encoding and synchronization. Use `--vary-effects` for the Skia comparison.

## Separate checks

```sh
PICASSO_TEST_SCOPE=isolation xmake run picasso-xpu-tests
PICASSO_TEST_SCOPE=images xmake run picasso-xpu-tests
xmake run picasso-xpu-smoke
xmake run picasso-xpu-smoke --exact
```

The isolation scope checks a rejected layer, save-stack integrity, earlier
commands, native layer reuse on supported adapters, uploads and readback.
The image scope adds 108 filtered image comparisons. Run without a scope for
the full pixel suite. Run the [smoke matrix](smoke.md) separately to test
combinations of drawing operations. The default smoke limit is one channel
unit. The exact mode fails on any differing byte.

## Cross-backend timings

Build `picasso_cpu_comparison` and `picasso-xpu-comparison` with the Skia
and Cairo options enabled. Pass their common binary directory and a separate
report directory to the benchmark runner.

```sh
python3 benchmark/picasso/check-backends.py "$BIN_DIR" "$REPORT_DIR" --runs 3 --target 3
python3 benchmark/picasso/check-backends.py "$BIN_DIR" "$REPORT_DIR" --runs 3 --target 3 --vary-effects
```

The runner keeps the native logs and reports the minimum, median and maximum
for 118 timings. These include 60 CPU shape comparisons, 26 effect comparisons,
16 region comparisons, four CPU path comparisons and 12 GPU completion
comparisons. Every repetition must reach the requested ratio. Omitting
`--target` preserves the stricter tenfold check. The independent pixel checks
still apply regardless of the measured speed.

The second invocation also checks 26 dynamic effect measurements for a total
of 144. Cases prefixed with `vary ` must cover the same effect names as the
translation suite. All GPU effect rows use the selected device, including
both image shadow offsets.
