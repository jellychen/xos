# Picasso smoke tests

The short device test compares every byte of a 79 × 59 target against the
Picasso CPU result. Each draw must change the translucent background unless
the blend operation explicitly preserves the destination. Image effect draws
use a separately prefiltered CPU control. The CPU suite also checks hand-derived
colors, aliased inputs, row padding, invalid parameters and recorded lifetimes.

```sh
xmake build picasso-xpu-smoke
xmake run picasso-xpu-smoke --exact
```

| Family | Required combinations | Count |
| --- | --- | ---: |
| Blend | 29 operators × 10 drawing styles × 2 coverage modes | 580 |
| Boolean | 5 operations × path or region × 4 rule and coverage settings | 40 |
| Pen | 3 caps × 3 joins × 4 dash and coverage settings | 36 |
| Source | 4 extensions × 3 source types × 2 sampling or interpolation modes, plus conic | 25 |
| Layer | 11 color transforms × 4 content and backdrop blur settings | 44 |
| Image | 25 effect plans × 6 entry points × 2 sampling settings | 300 |

The image plans include 11 color cases, 12 combinations of blur axes, quality
and edge extension, a shadow and an ordered shadow, hue, blur and contrast
sequence. The entry points draw an image, snapshot, mask, snapshot mask,
recorded picture or group. The mask takes alpha after the complete sequence.
Changing only RGB can therefore preserve the original mask.

`--exact` also checks every legal channel and alpha pair at all 513 opacity
levels supported by the fixed-point layer shader. The 16,875,648 comparisons
use an integer reference independent of the CPU filter and compositor.
A further 16,777,216 samples check all byte combinations of source alpha,
destination alpha and coverage for the saturate operator. The artistic blend
grid tests all alpha pairs with four coverage weights and seven operators
(1,835,008 pixels). The gradient grid tests 372,092 pixels across translucent
stops, discontinuities, repeat seams and transformed paint coordinates.
The pattern grid checks 425,248 pixels with both filters, four extension
rules and four mappings near half-texel and cancellation boundaries.
The contrast sweep covers all legal channel and alpha pairs at four gains
(131,584 samples) before any blur can obscure a byte difference.
Use `--isolated` on the scene runner to log the first differing sample of
each operation with its source, interpolation and effect parameters.

## Compare the matrix with Skia m144

On macOS the optional reference executable draws each case independently on
Skia Raster and Graphite on Metal. Both use the original tile. The Graphite
recorder explicitly uploads it before constructing image shaders and filters.
The reference libraries are linked only into benchmark targets.

The two reference images can disagree. The CSV column `reference_conflicts`
counts pixels where at least one channel differs by more than twice the
tolerance between Raster and Graphite. No common byte fits both intervals
at those pixels. The `compatible_errors` column counts over-limit pixels
elsewhere. Both sets still contribute to the original per-backend verdict.

Set `SKIA` to the m144 checkout with a Graphite build in `out/xcross`.
Set `PATHOPS` to its PathOps archive or `builtin` if libskia exports Op.
Set `CODECS` to the prefix containing libpng, libjpeg and libwebp.

```sh
export REPORT_DIR="$(mktemp -d)"
python3 benchmark/run-clean.py --picasso_only=y -m release --picasso_xpu=y \
  --picasso_xpu_reference="$SKIA" --picasso_bench_skia_root="$SKIA" \
  --picasso_bench_skia_libdir="$SKIA/out/xcross" --picasso_bench_skia_pathops="$PATHOPS" \
  --picasso_xpu_cairo="$CODECS" -- /bin/sh -ec '
  xmake build picasso-xpu-skia-tests
  python3 -B benchmark/picasso/check-skia.py \
    --bin-dir "$NXR_TEST_RUN_DIR/build/macosx/arm64/release" \
    --results "$REPORT_DIR/skia.csv"
'
```

The default gate allows one unit of absolute error per premultiplied channel.
Add `--exact` to require identical bytes. Omit `--bin-dir` to audit a saved
CSV with the same limit. The checker derives keys from the public enums,
requires both backends for every key, verifies the worst pixel and its
coordinates, and writes a Markdown summary next to a complete CSV. The live
gate preserves native errors even if every saved comparison passes.
An incomplete run, a duplicate, an unintended empty draw or a single
out-of-range channel fails the run.

Paint opacity acts as coverage in this fixture. The reference applies a
constant shader clip to model it. Saturate uses a Porter-Duff SkSL blender
because Skia has no matching built-in mode. Both blur quality settings use the
same Skia Gaussian reference. The source, snapshot and recorded entry points
share reference pixels. These checks cover their rendered output only.

To isolate Boolean construction, run `picasso_pathops_tests --geometry
--require-pixels --membership --topology`. Both resulting paths are rendered by
Skia. Use `--cpu-skia` in place of `--geometry` to render the Picasso result
with two rasterizers. These gates check every fixture, keep failed operations
visible and count hit-test differences independently of path command equality.

Use `picasso_pathops_tests --require-binary` for exact end-to-end binary
coverage against Skia Raster. Add `--gpu` to read the device result back
after each draw. The same run compares 1,152 translated quadratic and cubic
masks, 194 CPU region conversions and the quadratic and elevated cubic arches.
The standalone CPU and device tests also verify the translated masks against
frozen Skia m144 hashes. Combining `--require-binary` and `--require-pixels`
keeps both modes active and requires every binary sample to match exactly.

## Check the macOS public API and pixel matrix

Run from the repository root with an Apple silicon Metal device and the Xcode
command line tools. Set `GLM_INCLUDE` to the directory containing `glm/` and
`STB_INCLUDE` to the directory containing `stb_image.h`. Use an isolated build
so profiling flags do not affect performance comparisons.

```sh
export GLM_INCLUDE STB_INCLUDE
export REPORT_DIR="$(mktemp -d)"
flags="-fprofile-instr-generate -fcoverage-mapping"
python3 benchmark/run-clean.py --picasso_only=y -m release \
  --picasso_xpu=y --picasso_core_video=y --picasso_native_window=n \
  --picasso_svg=y --picasso_fonts=y --picasso_file_io=y \
  --picasso_image_load=y --picasso_stb_include="$STB_INCLUDE" \
  --picasso_glm=y --picasso_glm_include="$GLM_INCLUDE" \
  --cxxflags="$flags" --mxxflags="$flags" --ldflags="-fprofile-instr-generate" \
  -- /bin/sh -ec '
for target in picasso_tests picasso_platform_tests picasso-xpu-tests \
  picasso-xpu-metal-host picasso-xpu-smoke picasso-xpu-scenes
do
  xmake build "$target"
done
python3 benchmark/picasso/check-smoke.py --bin-dir "$NXR_TEST_RUN_DIR/build/macosx/arm64/release" \
  --glm-include "$GLM_INCLUDE" --report-dir "$REPORT_DIR" --extended
'
```

The checker runs the six binaries with fresh LLVM profiles. It extracts callable
public declarations directly in `XOS::Picasso` from `picasso.h` with the feature
flags above and matches them against executed functions by ABI symbol. Constructors
and destructors may have separate base and complete symbols. Function templates
use source file and body extent to distinguish overloads. Implicit, defaulted,
deleted and pure virtual members have no separately tested body in this inventory.
The current profile contains 256 entries. `public-api.csv` identifies the suites
that executed each signature, including failing pixel runs. The checker rejects
unexecuted entries and preserves failures from the pixel suites.

The checker derives the required tuples from the public enums and the table
above. Missing, duplicate and unexpected rows in `matrix.csv` fail the run.
`trace.csv` covers all 26 [scene recipes](random-scenes.md) across 96 seeds,
including the translated edge in seed 4434. Both checks use zero tolerance.

Omit `--extended` for the short run. The extended run also checks 10,005 ordered
seeds starting at 3000, at least 10,000 distinct final hashes, 32,000 consecutive
steps and 8,192 isolated steps. Final hashes must agree across replay modes.
The renderer compares the actual pixels before emitting hashes. Several sequences
can legitimately clear the entire target to transparent black.

These percentages describe calls exercised and specified combinations in the
selected build. They do not measure branch coverage, every possible composition,
native device execution of each filter, other platforms or Skia equivalence.
See [layer effects](effects.md) for device execution and Skia timing checks.
