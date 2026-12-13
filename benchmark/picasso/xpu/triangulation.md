# XPU triangle differential tests

The production sweep in `components/picasso/xpu/core` is adapted from the m144
Ganesh triangulators. Its BSD license is in that directory. The production library has
no Skia link requirement. The optional test target builds the two original translation
units and GrPathUtils from the configured reference tree.

Enable Picasso XPU and set `picasso_bench_skia_root` and `picasso_bench_skia_libdir`
to a matching m144 checkout and release library directory. Use a reference build with
compatible SkPath flags. Run these commands separately so timing failures cannot hide
geometry failures.

```sh
xmake build picasso-xpu-triangle-tests
xmake run picasso-xpu-triangle-tests
xmake run picasso-xpu-triangle-tests --gpu
xmake run picasso-xpu-triangle-tests --bench --gpu
xmake run picasso-xpu-triangle-tests --require-10x
xmake run picasso-xpu-tests
python3 benchmark/picasso/check-style.py --kernel
```

## Reading the results

- The default run compares ordered vertex counts, binary32 positions, and normalized
  coverage bits before viewport mapping. It also checks the repeated fourth strip
  corner. Both fill rules and both sampling modes are exercised. Seeds below 16384 use
  dyadic coordinates. The next 16384 use skew and unequal scales. Fixed fixtures
  include opposite windings, shared boundaries, tangencies, subpixel collapse, a
  stroke outline, holes and a self-intersection. Another 4,096 pairs of narrow
  contours exercise both sweep directions, mirrored coordinates, touching edges,
  subpixel gaps and long edges near the coordinate limit. The four combinations
  of fill rule and sampling mode add 16,384 stream comparisons.
- An empty stream can mean cancellation, degenerate input or a failed simplification.
  The original public writers return zero in all three cases. The test counts matching
  empty outputs separately. Allocation failures and geometry budget exceptions fail the run.
- The GPU option compares complete ARGB readbacks for selected pairs through one device.
  It isolates geometry and packing by keeping the rasterizer fixed. It also compares
  mixed translucent batches of 2, 8, 9 and 17 paths against uncached output.
- The standalone pixel suite exercises the Canvas path. Canvas resolves binary
  winding spans or analytic coverage in device coordinates and joins adjacent
  coverage knots into single-sample strips. The direct triangle test exercises
  the Ganesh-style mesh writer independently. Its allocation and timing numbers
  describe that writer. Use the [mixed scene suite](random-scenes.md) to test
  the complete Canvas pipeline, including clips, blending and saved layers.
- The rebuild benchmark converts each renderer's own prepared path to vertices every
  iteration. It alternates execution order and reports the median of seven samples after
  warmup. The ratio is Skia time divided by Picasso time. The optional record-only
  measurement drops pending draws before submission and has no GPU speed ratio.
- The supported input vocabulary includes lines, quadratic and cubic curves with normal
  winding or even-odd fill. Rational conics and inverse fills have no public Picasso path
  equivalent. The production upload budget is 1,048,576 triangles per path.

## Allocation regression

Run `xmake run picasso-xpu-allocation-tests` independently of the reference library.
This executable intercepts ordinary scalar and array C++ allocations on its test
thread. It builds 256 paths before measurement, warms the workspace and upload
buffer, then rebuilds every triangle twice. Both warm passes must have zero
ordinary heap requests and unchanged nonzero vertex totals. Larger paths can
exceed the retained capacity and legitimately allocate temporary pages.

The vertex differential suite also checks 22 analytic solid areas, including
overlap, cancellation, a 2,048-contour drawing and a small path immediately
after overflow. Matching empty streams alone cannot establish these areas.
