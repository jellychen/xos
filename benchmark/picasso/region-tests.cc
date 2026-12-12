/**
 * @file region-tests.cc
 * @brief Tests exact integer set operations, boundary extraction and device-space damage.
 */

#include "components/picasso/picasso.h"

#include <algorithm>
#include <array>
#include <limits>
#include <random>
#include <stdexcept>
#include <utility>
#if defined(XOS_PICASSO_HAS_APPKIT)
#include <thread>
#endif

namespace XOS::Picasso::Benchmark {
namespace {

/**
 * @brief Compares integer region membership against an independent condition.
 * @param condition Expected invariant.
 * @param message Failure description.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Evaluates half-open rectangle membership without region operations.
 * @param rect Integer edge coordinates.
 * @param x Column.
 * @param y Row.
 * @return Whether the pixel belongs to the rectangle.
 */
bool Inside(PixelRect rect, int x, int y) {
    return x >= rect.left_ && x < rect.right_ && y >= rect.top_ && y < rect.bottom_;
}

/**
 * @brief Checks all set operations and canonical rectangles against a small independent grid.
 */
void TestIntegerSets() {
    std::mt19937         random(17581);
    constexpr std::array operations{
        PathOperation::UNION,
        PathOperation::INTERSECTION,
        PathOperation::DIFFERENCE,
        PathOperation::XOR,
        PathOperation::REVERSE_DIFFERENCE};
    for (int trial = 0; trial < 60; ++trial) {
        std::array<PixelRect, 10> boxes;
        for (auto& rect : boxes) {
            const int x = static_cast<int>(random() % 19) - 10,
                      y = static_cast<int>(random() % 17) - 9;
            rect = {x, y, x + static_cast<int>(random() % 8), y + static_cast<int>(random() % 8)};
        }
        const auto   left = std::span(boxes).first(5), right = std::span(boxes).last(5);
        Region       a(left), b(right);
        const Region clip(PixelRect{-12, -12, 20, 20});
        for (std::size_t op = 0; op < operations.size(); ++op) {
            const auto result  = a.Combine(b, operations[op]);
            const auto outline = result.ToPath();
            Check(outline.ToRegion(clip) == result, "region boundary round trip");
            for (int y = -11; y < 17; ++y) {
                for (int x = -11; x < 17; ++x) {
                    const auto covers = [&](PixelRect rect) { return Inside(rect, x, y); };
                    const bool l      = std::ranges::any_of(left, covers),
                               r      = std::ranges::any_of(right, covers);
                    const std::array expected{l || r, l && r, l && !r, l != r, r && !l};
                    Check(result.Contains(x, y) == expected[op], "region boolean membership");
                    Check(
                        std::ranges::count_if(result.Rectangles(), covers) == int(expected[op]),
                        "disjoint iterator");
                }
            }
        }
        for (auto r : boxes) {
            int total = 0, covered = 0;
            for (int y = r.top_; y < r.bottom_; ++y) {
                for (int x = r.left_; x < r.right_; ++x) {
                    ++total;
                    covered += std::ranges::any_of(
                        left, [&](PixelRect rect) { return Inside(rect, x, y); });
                }
            }
            const auto expectation = !covered           ? RegionOverlap::OUTSIDE
                                     : covered == total ? RegionOverlap::INSIDE
                                                        : RegionOverlap::PARTIAL;
            Check(a.Classify(r) == expectation, "rectangle containment");
        }
        std::ranges::reverse(boxes);
        Check(Region(std::span(boxes).last(5)) == a, "canonical equality");
    }
    constexpr int low = std::numeric_limits<int>::min(), high = std::numeric_limits<int>::max();
    Region        edges(PixelRect{low, low, high, high});
    const Region  corner(PixelRect{high - 2, high - 3, high, high});
    Check(edges.Contains(corner) && edges.Intersects(corner), "maximal half-open bounds");
    Check(
        corner.Translated(1, 2) == Region(PixelRect{high - 1, high - 1, high, high}),
        "translation overflow");
    Check(
        edges.Translated(-8, -10).Bounds() == PixelRect{low, low, high - 8, high - 10},
        "translation underflow");
    Check(
        edges.Combine(corner, PathOperation::DIFFERENCE).Classify(corner.Bounds()) ==
            RegionOverlap::OUTSIDE,
        "extreme coordinate sweep");
}

/**
 * @brief Checks fixed-grid curves, viewport clipping and both fill rules against frozen masks.
 */
void TestBinaryCurveMasks() {
    constexpr int                          kWidth = 97, kHeight = 83;
    /*
     * Picasso 24.8 regression hashes at exact pixel centers, with half ties rounded up.
     * The separate Skia differential suite measures the remaining curve error.
     */
    constexpr std::array<std::uint64_t, 6> kExpected{
        0x8de0d9050764c934,
        0x168da7fb96027aff,
        0xe55d3582ba0aa632,
        0x8206d7bec82a6d4e,
        0x4020c39574757e65,
        0x04733dd3ada6e265};
    std::array<std::uint64_t, 6> digests;
    digests.fill(14695981039346656037ULL);
    std::mt19937 random(982351);
    Image        image(kWidth, kHeight);
    Canvas       canvas(image);
    Paint        paint;
    paint.SetColor(0xffffffff);
    paint.SetAntialias(false);

    /**
     * @brief Samples a 24.8 control point, including points outside each viewport edge.
     * @return Next deterministic point in drawing order.
     */
    const auto point = [&] {
        return Point{
            (static_cast<int>(random() % 32000) - 5400) / 256.0,
            (static_cast<int>(random() % 29000) - 5200) / 256.0};
    };
    for (int trial = 0; trial < 96; ++trial) {
        Path path;
        for (int contour = 0; contour < 1 + trial % 3; ++contour) {
            path.MoveTo(point());
            for (int k = 0; k < 1 + (trial + contour) % 4; ++k) {
                const auto first = point(), second = point(), end = point();
                path.CubicTo(first, second, end);
            }
            if ((trial + contour) % 2) {
                path.Close();
            }
        }
        for (std::size_t phase = 0; phase < digests.size(); ++phase) {
            constexpr std::array<Point, 3> kPlacements{
                Point{},
                Point{-11, 7},
                Point{13, -17}
            };
            paint.SetFillRule(phase < 3 ? FillRule::WINDING : FillRule::EVEN_ODD);
            canvas.Clear();
            canvas.Draw(path, kPlacements[phase % 3], paint);
            for (auto pixel : std::as_const(image).Pixels()) {
                digests[phase] = (digests[phase] ^ (pixel != 0)) * 1099511628211ULL;
            }
        }
    }
    Check(digests == kExpected, "binary curve masks at translated viewport edges");

    /*
     * The implicit closing edge is only seven subpixels high and starts at
     * a half-pixel ordinate. Its extrapolation must stop at the polygon bounds.
     */
    Path shallow;
    shallow.MoveTo({49.64453125, 40.52734375});
    shallow.CubicTo({68.5859375, 23.62890625}, {46.6875, 55.234375}, {22.20703125, 40.5});
    for (int offset : {0, 5, -4}) {
        canvas.Clear();
        canvas.Draw(shallow, {double(offset), 0}, paint);
        const auto row = std::as_const(image).Row(40);
        for (int x = 0; x < kWidth; ++x) {
            Check(
                (row[x] != 0) == (x == 50 + offset),
                "subpixel closing edge stays within polygon bounds");
        }
    }
}

/**
 * @brief Checks spilled canonical bands, shared ownership and saturation during translation.
 */
void TestRegionBandStorage() {
    constexpr int             kMax = std::numeric_limits<int>::max();
    std::array<PixelRect, 83> bars;
    for (int i = 0; i < static_cast<int>(bars.size()); ++i) {
        bars[i] = {kMax - 250 + 3 * i, -11, kMax - 249 + 3 * i, 37};
    }
    const Region stripes(bars);
    const auto   shared    = stripes;
    const auto   shifted   = shared.Translated(-51, 13);
    const auto   saturated = shared.Translated(25, 7);
    const Region cut(PixelRect{kMax - 250, 4, kMax, 5});
    const auto   halves = stripes.Subtract(cut);
    Check(
        halves.Rectangles().size() == bars.size() * 2 && shifted.Rectangles().size() == bars.size(),
        "large bands preserve all separated runs");
    for (int i = 0; i < static_cast<int>(bars.size()); ++i) {
        const int x = bars[i].left_;
        Check(
            shifted.Contains(x - 51, 2) && !halves.Contains(x, 4) && halves.Contains(x, 5) &&
                stripes.Contains(x, 4),
            "translated and shared band ownership");
        if (x < kMax - 25) {
            Check(saturated.Contains(x + 25, -4), "representable translated stripe");
        }
    }
    Check(
        saturated.Rectangles().size() == 75 && saturated.Rectangles().back().right_ == kMax - 2,
        "saturating translation removes collapsed intervals");
}

/**
 * @brief Verifies path scan conversion, region clearing, clipped paints, strokes and cropped
 * layers.
 */
void TestRegionCanvas() {
    const Region viewport(PixelRect{0, 0, 40, 33});
    const Region outer(PixelRect{2, 3, 32, 28}), hole(PixelRect{8, 9, 22, 20});
    auto         dirty = outer.Combine(hole, PathOperation::DIFFERENCE);
    const auto   ring  = dirty;
    dirty.Add({33, 5, 38, 23});
    Check(!ring.Contains(34, 6) && dirty.Contains(34, 6), "independent region copy");
    Path shape;
    shape.MoveTo({2.1, 1.4});
    shape.CubicTo({35, -3}, {39, 35}, {5, 29});
    shape.Close();
    shape.AddRectangle({8, 9}, 14, 11);
    Paint fill;
    fill.SetColor(0xff876532);
    fill.SetAntialias(false);
    for (auto rule : {FillRule::WINDING, FillRule::EVEN_ODD}) {
        fill.SetFillRule(rule);
        Image expected(40, 33), actual(40, 33);
        Canvas(expected).Draw(shape, fill);
        Canvas(actual).DrawRegion(shape.ToRegion(dirty, rule), fill);
        for (int y = 0; y < 33; ++y) {
            for (int x = 0; x < 40; ++x) {
                const auto i = y * 40 + x;
                Check(
                    actual.Pixels()[i] == (dirty.Contains(x, y) ? expected.Pixels()[i] : 0),
                    "binary path conversion");
            }
        }
    }
    Image  image(40, 33);
    Canvas canvas(image);
    canvas.Clear(0xffabcdef);
    canvas.Save();
    canvas.SetTransform({.tx_ = 7, .ty_ = 6});
    canvas.Clip(dirty);
    canvas.Clear(viewport, 0x80402010);
    canvas.Restore();
    for (int y = 0; y < 33; ++y) {
        for (int x = 0; x < 40; ++x) {
            Check(
                image.Pixels()[y * 40 + x] == (dirty.Contains(x, y) ? 0x80402010u : 0xffabcdefu),
                "device damage clear");
        }
    }
    canvas.Clear();
    canvas.Save();
    canvas.Clip(dirty);
    Path nested;
    nested.AddRectangle({4, 7}, 25, 16);
    canvas.Clip(nested);
    canvas.DrawRect(1, 1, 32, 28, fill);
    canvas.Restore();
    for (int y = 0; y < 33; ++y) {
        for (int x = 0; x < 40; ++x) {
            Check(
                image.Pixels()[y * 40 + x] ==
                    (dirty.Contains(x, y) && Inside({4, 7, 29, 23}, x, y) ? 0xff876532u : 0u),
                "nested dirty clip");
        }
    }
    canvas.Clear();
    canvas.SaveLayer({4, 5, 26, 18});
    canvas.Clear(dirty, 0xff887766);
    canvas.Restore();
    for (int y = 0; y < 33; ++y) {
        for (int x = 0; x < 40; ++x) {
            Check(
                image.Pixels()[y * 40 + x] ==
                    (dirty.Contains(x, y) && Inside({4, 5, 30, 23}, x, y) ? 0xff887766u : 0u),
                "cropped layer damage");
        }
    }
    canvas.Clear();
    canvas.SetTransform({.tx_ = 2, .ty_ = 1});
    Paint stroke;
    stroke.SetStyle(PaintStyle::STROKE);
    stroke.SetStrokeWidth(2);
    canvas.DrawRegion(ring, stroke);
    Check(
        image.Pixels()[10 * 40 + 5] == 0 && image.Pixels()[10 * 40 + 16] != 0,
        "stroke excludes internal band seams");
    Image  expected(40, 33);
    Canvas other(expected);
    other.SetTransform({.tx_ = 2, .ty_ = 1});
    Path perimeter;
    perimeter.AddRectangle({2, 3}, 30, 25);
    perimeter.AddRectangle({8, 9}, 14, 11);
    other.Draw(perimeter, stroke);
    Check(std::ranges::equal(image.Pixels(), expected.Pixels()), "strokes follow both perimeters");
}

}

/**
 * @brief Runs the region membership and canvas integration suites.
 */
void TestRegions() {
    TestIntegerSets();
    TestBinaryCurveMasks();
    TestRegionBandStorage();
    TestRegionCanvas();
#if defined(XOS_PICASSO_HAS_APPKIT)
    /*
     * Interleave two independent canvases while the shared helpers are active.
     * Padding is not assumed and clipped end pixels are verified on every scanline.
     */
    const auto render = [](std::uint32_t color) {
        Image  target(641, 73);
        Canvas canvas(target);
        Paint  ink;
        ink.SetColor(color);
        for (int pass = 0; pass < 24; ++pass) {
            canvas.Clear(0xff17202a);
            canvas.DrawRect(5, 3, 629, 65, ink);
            for (int y = 0; y < target.Height(); ++y) {
                for (int x = 0; x < target.Width(); ++x) {
                    if (target.Row(y)[x] != (Inside({5, 3, 634, 68}, x, y) ? color : 0xff17202au)) {
                        return false;
                    }
                }
            }
        }
        return true;
    };
    bool        first = false;
    std::thread worker([&] { first = render(0xff253871); });
    const bool  second = render(0xff623914);
    worker.join();
    Check(first && second, "concurrent fills complete synchronously");
#endif
}

}
