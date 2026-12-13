/**
 * @file picasso-tests.cc
 * @brief Exercises path geometry, analytic coverage, and pixel kernels.
 */

#include "components/picasso/picasso.h"
#include "path-topology.h"
#include "test-font.h"
#include "../../components/picasso/geometry/path-geometry.h"
#include "components/picasso/opt/fill.h"
#include "components/picasso/geometry/rasterize.h"
#include "components/picasso/geometry/coverage.h"
#include "components/picasso/geometry/convex-turn.h"
#include "components/picasso/geometry/stroke.h"
#include "../../components/picasso/geometry/flatten.h"
#include "components/picasso/geometry/path-operation.h"

#if defined(XOS_PICASSO_HAS_FONTS)
#include "components/picasso/font/true-type-font.h"
#if defined(XOS_PICASSO_HAS_FILE_IO)
#include <fstream>
#endif
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::Picasso::Benchmark {
/**
 * @brief Runs the integer region integration checks.
 */
void TestRegions();

/**
 * @brief Exercises recording, nested playback and managed image generations.
 */
void TestRecorder();

/**
 * @brief Verifies mutable and immutable blur results after edits through retained pointers.
 */
void TestVerifiedBlur();

/**
 * @brief Verify source-space image and mask effects against independent fixtures.
 * @throws std::runtime_error On an invalid color, filter order or recorded result.
 */
void TestImageEffects();

/**
 * @brief Check portable display formats, file resources and move semantics.
 * @throws std::runtime_error On a failed resource check.
 */
void TestPortableSmoke();

#if defined(XOS_PICASSO_HAS_CORE_VIDEO)
/**
 * @brief Exercises direct mappings of native Apple pixel buffers.
 */
void TestPixelBuffers();
#endif
}

namespace {

using namespace XOS::Picasso;

/**
 * @brief Stops on a failed invariant in every build mode.
 * @param condition Whether the tested invariant holds.
 * @param message Identifier for the failed test.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Checks large strided replacements on unaligned row starts and partial vector tails.
 */
void TestStridedRasterWrites() {
    /*
     * Cover all short-run store boundaries with unaligned addresses and
     * verify that neither guard word is touched, even for a single pixel.
     */
    constexpr int           kHeight = 193;
    constexpr std::uint32_t kGuard = 0xff125a94, kFill = 0xffa63c18;
    for (std::size_t width = 1; width <= 129; ++width) {
        for (std::size_t offset = 1; offset <= 8; ++offset) {
            std::array<std::uint32_t, 138> pixels;
            pixels.fill(kGuard);
            Detail::FillRun(pixels.data() + offset, width, kFill);
            for (std::size_t x = 0; x < pixels.size(); ++x) {
                const auto expected = x >= offset && x < offset + width ? kFill : kGuard;
                Require(pixels[x] == expected, "Bounded short scanline fill");
            }
        }
    }

    /*
     * Check the strided kernels on both sides of their vector and row thresholds.
     */
    for (std::size_t width : {63, 64, 65, 255, 256, 257, 511, 512, 513}) {
        const auto                 stride = width + 7;
        std::vector<std::uint32_t> words(stride * kHeight + 2, kGuard);
        std::vector<std::uint32_t> gradient(width);
        for (std::size_t x = 0; x < width; ++x) {
            gradient[x] = 0xff000000u | static_cast<std::uint32_t>(x * 317);
        }
        auto target = std::span(words).subspan(1, (kHeight - 1) * stride + width);
        for (bool repeat : {false, true}) {
            if (repeat) {
                Detail::RepeatPixelRow(target, stride, gradient, kHeight);
            } else {
                Detail::FillPixelRows(target, stride, width, kHeight, kFill);
            }
            for (int y = 0; y < kHeight; ++y) {
                for (std::size_t x = 0; x < stride; ++x) {
                    const auto expected = x >= width ? kGuard : repeat ? gradient[x] : kFill;
                    Require(
                        words[1 + y * stride + x] == expected, "strided fill and gradient padding");
                }
            }
            Require(words.front() == kGuard && words.back() == kGuard, "outer raster guards");
        }
    }
}

/**
 * @brief Checks full and fractional solid coverage on opaque and translucent sources.
 */
void TestWideSolidCoverage() {
    constexpr int   kWidth = 385, kHeight = 213;
    const PixelRect bounds{0, 0, kWidth, kHeight};
    Path            shape;
    shape.MoveTo({4.5, 7.25});
    shape.CubicTo({190, -17}, {440, 106}, {311, 195.5});
    shape.LineTo({53, 201});
    shape.Close();
    Image                 image(kWidth, kHeight);
    Canvas                canvas(image);
    std::vector<unsigned> masks(kWidth * kHeight);
    Detail::RasterizePath(
        shape,
        bounds,
        FillRule::WINDING,
        Antialias::GRAY,
        0.1,
        &masks,
        [](void* data, PixelRect rect, unsigned mask) {
            auto& values = *static_cast<std::vector<unsigned>*>(data);
            for (int y = rect.top_; y < rect.bottom_; ++y) {
                std::fill_n(
                    values.begin() + y * kWidth + rect.left_, rect.right_ - rect.left_, mask);
            }
        });
    for (auto op : {BlendOperator::SOURCE, BlendOperator::SOURCE_OVER}) {
        const std::uint32_t     source      = op == BlendOperator::SOURCE ? 0x80642918 : 0xff39878d;
        constexpr std::uint32_t kBackground = 0xa0484268;
        Paint                   paint;
        paint.SetColor(source);
        paint.SetOperator(op);
        canvas.Clear(kBackground);
        canvas.Draw(shape, paint);
        for (std::size_t i = 0; i < masks.size(); ++i) {
            std::uint32_t expected = 0;
            for (unsigned shift = 0; shift < 32; shift += 8) {
                const auto foreground = (((source >> shift) & 255) * masks[i] + 127) / 255;
                const auto background =
                    (((kBackground >> shift) & 255) * (255 - masks[i]) + 127) / 255;
                expected |= (foreground + background) << shift;
            }
            Require(std::as_const(image).Pixels()[i] == expected, "wide solid coverage rounding");
        }
    }
}

/**
 * @brief Creates a solid fill paint for a test draw.
 * @param color Premultiplied color.
 * @param rule Fill rule.
 * @return Configured paint.
 */
Paint FillPaint(std::uint32_t color, FillRule rule = FillRule::PATH) {
    Paint paint;
    paint.SetColor(color);
    paint.SetFillRule(rule);
    return paint;
}

/**
 * @brief Creates a fill paint sharing gradient stops.
 * @param gradient Gradient source.
 * @return Configured paint.
 */
Paint FillPaint(const Gradient& gradient) {
    Paint paint;
    paint.SetGradient(gradient);
    return paint;
}

/**
 * @brief Creates a stroke paint with the requested outline settings.
 * @param color Premultiplied color.
 * @param style Line settings including caps, joins, and dashes.
 * @param tolerance Curve tolerance in user units.
 * @return Configured paint.
 */
Paint StrokePaint(std::uint32_t color, const StrokeStyle& style, double tolerance = 0.1) {
    auto paint = FillPaint(color);
    paint.SetStyle(PaintStyle::STROKE);
    paint.SetStrokeStyle(style);
    paint.SetTolerance(tolerance);
    return paint;
}

/**
 * @brief Calculates the source-over result independently per channel.
 * @param destination Premultiplied ARGB destination.
 * @param source Premultiplied ARGB source.
 * @return Expected packed result.
 */
std::uint32_t ReferenceBlend(std::uint32_t destination, std::uint32_t source) {
    const unsigned remaining = 255 - (source >> 24);
    std::uint32_t  result    = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const unsigned value =
            ((source >> shift) & 255) + ((((destination >> shift) & 255) * remaining) + 127) / 255;
        result |= value << shift;
    }
    return result;
}

/**
 * @brief Verifies byte rounding, clipping, unaligned spans and SIMD tails.
 */
void TestComposite() {
    /*
     * Each alpha is tested across mixed destination channels and premultiplied
     * sources. The clipped draw has an unaligned start and a non-vector tail.
     */
    Image image(39, 2);
    for (std::uint32_t alpha = 0; alpha < 256; ++alpha) {
        std::array<std::uint32_t, 78> expected{};
        const std::uint32_t           source =
            (alpha << 24) | ((alpha / 2) << 16) | ((alpha / 3) << 8) | (alpha / 7);
        for (std::uint32_t pixel = 0; pixel < expected.size(); ++pixel) {
            const std::uint32_t channel = (pixel * 31 + alpha * 7) % 256;
            const std::uint32_t destination =
                (channel << 24) | ((channel / 3) << 16) | ((channel / 2) << 8) | (channel / 5);
            image.Pixels()[pixel] = destination;
            const auto x          = pixel % image.Width();
            expected[pixel] = x >= 1 && x < 38 ? ReferenceBlend(destination, source) : destination;
        }
        Canvas(image).DrawRect({1, -1, 37, 3}, FillPaint(source));
        Require(std::ranges::equal(image.Pixels(), expected), "Source-over channel rounding");
    }

    Canvas(image).DrawRect(std::numeric_limits<int>::max(), 0, 5, 5, FillPaint(0xffffffff));
    Canvas(image).DrawRect(0, 0, -5, -5, FillPaint(0xffffffff));
    Canvas(image).DrawRect({-1, 0, 2, 1}, FillPaint(0xffabcdef));
    Require(image.Pixels()[0] == 0xffabcdef, "Rectangle clipping");
}

/**
 * @brief Replays native ARGB fixtures for every operator with and without an alpha mask.
 */
void TestOperatorFixtures() {
    /*
     * The Saturate fixtures round the covered source increment once. For
     * channel c, source alpha a and destination alpha b, that increment
     * is c times min(1, (255-b)/a) times mask/255, or zero for a zero alpha.
     */
    constexpr std::array direct{
        0x51d88627df287325ull, 0xa781ec2c7626e486ull, 0xc0abc36be7c2747cull, 0xb311532af6eb399bull,
        0xc349b5dbc6368b5aull, 0x645a3f04c332b96bull, 0x4d558547f8119853ull, 0xec094b1154f8aa56ull,
        0x5fe32986d8c4fba3ull, 0x1ae5182a620c8cd9ull, 0x597597bb2ff67f10ull, 0x20875422db9d338cull,
        0xdf614de0f513ed5dull, 0xf721b651cfa29b47ull, 0x6ceea75154587a4eull, 0xf4ee55f5ba6ef410ull,
        0xc123672cab6e0284ull, 0xd055d19715611b80ull, 0xff707bb0a8e4edeaull, 0xd55565e3565a4347ull,
        0x5f9c78d070e41d87ull, 0xa01d248ee2cbf9b2ull, 0xdd7a025ed21b048bull, 0xdc54a78a1266ac6bull,
        0xb8507189b0e1513eull, 0xd1bed7bbb30d27bdull, 0x448ca31a20e95656ull, 0x7285a31ff138f17cull,
        0x53b79d716cb9d28full};
    constexpr std::array masked{
        0x1ae5182a620c8cd9ull, 0xdf254b345b3956deull, 0x76210701494e2f36ull, 0x457893c82806e5bfull,
        0x3021d8769b1fae72ull, 0xfc156a37bff32ec9ull, 0x4d558547f8119853ull, 0x65666f6af8d500eaull,
        0x8fb2ffa4461f9249ull, 0x4145264346077171ull, 0xe903f40deac47a5eull, 0x14761495314e6ba0ull,
        0xa370655617906b93ull, 0xe9f791a8acfc6c6dull, 0x3de0addb6008cdceull, 0xea2ac8fb1d028646ull,
        0x8a1396cf949046b1ull, 0x6b3150ef5f653c3full, 0x014e2ab49ce646c3ull, 0xb8a96a09fab4fb89ull,
        0x549da29e60b79840ull, 0x3c0119637f06d4c0ull, 0xb2785672d7884212ull, 0xa70478820f5f0ff0ull,
        0x71e9ce6e91904033ull, 0x9655ba213635679bull, 0xd9b54767cc0d4403ull, 0xd63ed9d20210cf0dull,
        0x4597e80a45899cbcull};
    Image                           source(32, 32);
    Image                           image(32, 32);
    Canvas                          canvas(image);
    std::array<std::uint32_t, 1024> backdrop{};
    std::mt19937                    random(234);
    /**
     * @brief Generates a legal premultiplied pixel with independently distributed channels.
     * @return Native ARGB word.
     */
    const auto nextPixel = [&]() -> std::uint32_t {
        const unsigned a = random() % 256;
        const unsigned r = random() % (a + 1);
        const unsigned g = random() % (a + 1);
        const unsigned b = random() % (a + 1);
        return a << 24 | r << 16 | g << 8 | b;
    };
    for (std::size_t i = 0; i < backdrop.size(); ++i) {
        backdrop[i]        = nextPixel();
        source.Pixels()[i] = nextPixel();
    }
    backdrop[0]        = 0xff7342aa;
    source.Pixels()[0] = 0xffe2843b;
    backdrop[1] = source.Pixels()[2] = 0xff000000;
    backdrop[2] = source.Pixels()[1] = 0xffffffff;
    Paint paint;
    paint.SetColor(0x9a6e074d);
    for (std::size_t i = 0; i < direct.size(); ++i) {
        const auto mode = static_cast<BlendOperator>(i);
        paint.SetOperator(mode);
        for (const bool mask : {false, true}) {
            std::ranges::copy(backdrop, image.Pixels().begin());
            if (mask && (mode == BlendOperator::SOURCE_IN || mode == BlendOperator::SOURCE_OUT ||
                         mode == BlendOperator::DESTINATION_IN ||
                         mode == BlendOperator::DESTINATION_ATOP)) {
                /*
                 * The original fixture composites a masked source over the full
                 * surface. Keep its hashes and request that scope explicitly.
                 */
                canvas.SaveLayer(paint);
                canvas.DrawMask(source, {}, FillPaint(0x9a6e074d));
                Require(canvas.Restore(), "Restore masked fixture");
            } else if (mask) {
                canvas.DrawMask(source, {}, paint);
            } else {
                canvas.DrawImage(source, {}, paint);
            }
            std::uint64_t digest = 14695981039346656037ull;
            for (const auto pixel : image.Pixels()) {
                digest = (digest ^ pixel) * 1099511628211ull;
            }
            Require(digest == (mask ? masked[i] : direct[i]), "Native ARGB operator fixture");
        }
    }
    /*
     * Color burn keeps a fully saturated backdrop channel even when its
     * source is zero. Here the backdrop contributes all 107 red levels.
     */
    canvas.Clear(0x6b6b4715);
    paint.SetColor(0x40000716);
    paint.SetOperator(BlendOperator::COLOR_BURN);
    canvas.DrawPaint(paint);
    Require(((image.Pixels()[0] >> 16) & 255) == 107, "Color burn saturated backdrop");
}

/**
 * @brief Checks vector fills for all word alignments, short tails and padded rows.
 */
void TestSolidFillSpans() {
    constexpr int           width = 161;
    Image                   image(width, 3);
    Canvas                  canvas(image);
    constexpr std::uint32_t backdrop   = 0xff271635;
    constexpr std::uint32_t foreground = 0xff2947af;
    const auto              paint      = FillPaint(foreground);
    for (int start = 0; start < 16; ++start) {
        for (int count = 0; count <= 129; ++count) {
            canvas.Clear(backdrop);
            canvas.DrawRect(start, 1, count, 1, paint);
            for (int i = 0; i < 3 * width; ++i) {
                const bool painted = i >= width + start && i < width + start + count;
                Require(
                    image.Pixels()[i] == (painted ? foreground : backdrop),
                    "Vector fill bounded by the requested span");
            }
        }
    }
}

/**
 * @brief Exercises the entire 565 domain, strided rows, unaligned storage and short SIMD tails.
 */
void TestPackedRows() {
    constexpr int             width = 257, height = 256, stride = width * 2 + 3;
    std::vector<std::uint8_t> storage(stride * height + 1, 0x5a);
    auto                      bytes = std::span(storage).subspan(1);
    const PixelBuffer         buffer{bytes, width, height, stride, PixelFormat::RGB565};
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto input = static_cast<std::uint16_t>(y * width + x);
            std::memcpy(bytes.data() + y * stride + 2 * x, &input, 2);
        }
    }
    auto image = Image::FromPixels(buffer);
    for (unsigned i = 0; i < image->Pixels().size(); ++i) {
        const auto     packed = static_cast<std::uint16_t>(i);
        const unsigned r      = ((packed >> 11) * 255 + 15) / 31;
        const unsigned g      = (((packed >> 5) & 63) * 255 + 31) / 63;
        const unsigned b      = ((packed & 31) * 255 + 15) / 31;
        Require(
            image->Pixels()[i] == (0xff000000u | (r << 16) | (g << 8) | b),
            "All RGB565 inputs expand to nearest bytes");
        const unsigned v   = i % 256;
        image->Pixels()[i] = 0xff000000u | (v << 16) | ((255 - v) << 8) | v;
    }
    image->CopyTo(buffer);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const unsigned v  = (y * width + x) % 256;
            const unsigned rb = (v * 31 + 127) / 255;
            const unsigned g  = ((255 - v) * 63 + 127) / 255;
            std::uint16_t  packed;
            std::memcpy(&packed, bytes.data() + y * stride + 2 * x, 2);
            Require(
                packed == ((rb << 11) | (g << 5) | rb),
                "All source channel values pack to nearest RGB565");
        }
        Require(bytes[y * stride + 2 * width] == 0x5a, "RGB565 keeps row padding intact");
    }
}

/**
 * @brief Checks clip-wide drawing, mask positioning, transparent edges and aliasing.
 */
void TestMaskAndPaint() {
    Image image(6, 3);
    Image mask(1, 1);
    mask.Pixels()[0] = 0xffffffff;
    Canvas canvas(image);
    Path   clip;
    clip.AddRectangle({1, 0}, 4, 2);
    canvas.Clip(clip);
    canvas.SetTransform({.tx_ = 2});
    auto red = FillPaint(0xffff0000);
    red.SetStyle(PaintStyle::STROKE);
    canvas.DrawPaint(red);
    Require(
        image.Pixels()[0] == 0 && image.Pixels()[1] == 0xffff0000 &&
            image.Pixels()[4] == 0xffff0000 && image.Pixels()[5] == 0,
        "Clip-wide paint ignores stroke geometry");
    Paint replace;
    replace.SetColor(0xff0000ff);
    replace.SetOperator(BlendOperator::SOURCE);
    canvas.DrawMask(mask, {0.5, 0}, replace);
    Require(
        image.Pixels()[2] == 0xff80007f && image.Pixels()[3] == image.Pixels()[2] &&
            image.Pixels()[4] == 0xffff0000,
        "Bilinear mask extends transparently");
    replace.SetOperator(BlendOperator::DESTINATION_IN);
    canvas.DrawMask(mask, {}, replace);
    Require(
        image.Pixels()[1] == 0xffff0000 && image.Pixels()[2] == 0xff80007f &&
            image.Pixels()[3] == 0xff80007f,
        "Destination-in preserves pixels outside the mask");
    canvas.SetTransform({});
    canvas.ResetClip();
    replace.SetColor(0xffffffff);
    replace.SetOperator(BlendOperator::SOURCE);
    image.Pixels()[3] = 0;
    image.Pixels()[4] = 0;
    canvas.DrawMask(image, {1, 0}, replace);
    Require(
        image.Pixels()[3] == 0xffffffff && image.Pixels()[4] == 0,
        "Overlapping mask snapshots its source");

    for (const auto mode :
         {BlendOperator::SOURCE_IN,
          BlendOperator::SOURCE_OUT,
          BlendOperator::DESTINATION_IN,
          BlendOperator::DESTINATION_ATOP}) {
        canvas.Clear(0x80800000);
        Path narrow;
        narrow.AddRectangle({2, 0}, 2, 1);
        canvas.Clip(clip);
        auto ink = FillPaint(0xff004000);
        ink.SetOperator(mode);
        canvas.Draw(narrow, ink);
        const auto expected = mode == BlendOperator::SOURCE_IN        ? 0x80002000u
                              : mode == BlendOperator::SOURCE_OUT     ? 0x7f002000u
                              : mode == BlendOperator::DESTINATION_IN ? 0x80800000u
                                                                      : 0xff802000u;
        Require(
            image.Pixels()[0] == 0x80800000 && image.Pixels()[1] == 0x80800000 &&
                image.Pixels()[2] == expected && image.Pixels()[3] == expected &&
                image.Pixels()[4] == 0x80800000 && image.Pixels()[5] == 0x80800000,
            "Porter-Duff draws preserve pixels outside the shape");
        mask.Pixels()[0] = 0x80000000;
        canvas.Clear(0x80800000);
        canvas.DrawMask(mask, {2, 0}, ink);
        const auto partial = mode == BlendOperator::SOURCE_IN || mode == BlendOperator::SOURCE_OUT
                                 ? 0x80401000u
                             : mode == BlendOperator::DESTINATION_IN ? 0x80800000u
                                                                     : 0xc0801000u;
        Require(
            image.Pixels()[1] == 0x80800000 && image.Pixels()[2] == partial &&
                image.Pixels()[3] == 0x80800000,
            "Half mask interpolates the complete Porter-Duff operation");
        canvas.Clear(0x80800000);
        canvas.SaveLayer(ink);
        canvas.Draw(narrow, FillPaint(0xff004000));
        Require(canvas.Restore(), "Restore Porter-Duff layer");
        Require(
            image.Pixels()[0] == 0x80800000 && image.Pixels()[1] == 0 && image.Pixels()[4] == 0 &&
                image.Pixels()[5] == 0x80800000,
            "An explicit layer blends its transparent exterior within the clip");
        canvas.ResetClip();
    }
    auto gradient = Gradient::Linear(
        {
            0, 0
    },
        {4, 0},
        std::array{ColorStop{0, 0xff000000}, ColorStop{1, 0xffffffff}});
    gradient.SetUserTransform({});
    canvas.SetTransform({.tx_ = 1});
    canvas.SaveLayer({0, 0, 3, 2});
    canvas.DrawPaint(FillPaint(gradient));
    Require(
        canvas.Restore() && image.Pixels()[1] == gradient.Sample({0.5, 0.5}) &&
            image.Pixels()[3] == gradient.Sample({2.5, 0.5}),
        "Layer paint retains user-space gradient coordinates");
}

/**
 * @brief Checks tiled image patterns, seams, snapshot lifetime and layer placement.
 */
void TestImagePatterns() {
    Image                   tile(2, 1);
    constexpr std::uint32_t red = 0xffff0000, blue = 0xff0000ff;
    tile.Pixels()[0] = red;
    tile.Pixels()[1] = blue;
    Image  target(6, 2);
    Canvas canvas(target);
    Paint  paint;
    paint.SetImageFilter(ImageFilter::NEAREST);
    constexpr std::array modes{
        ImageExtend::NONE, ImageExtend::PAD, ImageExtend::REPEAT, ImageExtend::REFLECT};
    constexpr std::array<std::array<std::uint32_t, 6>, 4> expected{
        {{0, 0, red, blue, 0, 0},
         {red, red, red, blue, blue, blue},
         {red, blue, red, blue, red, blue},
         {blue, red, red, blue, blue, red}}
    };
    Path rect;
    rect.AddRectangle({0, 0}, 6, 1);
    for (std::size_t i = 0; i < modes.size(); ++i) {
        paint.SetImagePattern(tile, modes[i], {.tx_ = 2});
        canvas.Clear();
        canvas.Draw(rect, paint);
        Require(
            std::ranges::equal(target.Pixels().first(6), expected[i]),
            "Nearest image-pattern extension");
    }
    paint.SetImagePattern(tile, ImageExtend::NONE, {.tx_ = 0.5});
    canvas.Clear();
    canvas.DrawPaint(paint);
    Require(
        target.Pixels()[0] == red && target.Pixels()[1] == red && target.Pixels()[2] == 0,
        "Nearest transparent pattern includes only the leading edge");
    paint.SetImagePattern(tile, ImageExtend::REPEAT, {.tx_ = 2.5});
    canvas.Clear();
    canvas.DrawPaint(paint);
    Require(
        target.Pixels()[0] == red && target.Pixels()[2] == red && target.Pixels()[4] == red,
        "Nearest repeat selects the first texel at negative, zero and positive seams");
    paint.SetImageFilter(ImageFilter::BILINEAR);
    paint.SetImagePattern(tile, ImageExtend::REPEAT, {.tx_ = 0.5});
    tile.Pixels()[0] = 0;
    canvas.Clear();
    canvas.SaveLayer({1, 0, 4, 1});
    canvas.DrawPaint(paint);
    Require(
        canvas.Restore() && target.Pixels()[0] == 0 && target.Pixels()[1] == 0xff7f007f &&
            target.Pixels()[4] == 0xff7f007f,
        "Bilinear periodic seam on a cropped layer");
    tile.Pixels()[0] = 0x80800000;
    canvas.Clear();
    canvas.DrawMask(tile, {}, paint);
    Require(
        target.Pixels()[0] == 0x80400040 && target.Pixels()[1] == 0xff7f007f &&
            target.Pixels()[2] == 0,
        "Independent image pattern and mask sampling");
    paint.SetColor(red);
    canvas.DrawRect(0, 0, 6, 1, paint);
    Require(target.Pixels()[2] == red, "Solid paint replaces the image source");
}

/**
 * @brief Checks path queries, boolean short cuts and fixed-point edge ties.
 */
void TestPathQueries() {
    /*
     * A near-tangent cubic has two intersections with this scanline. The
     * nearer crossing lies about 0.000217 units to the right of the probe.
     */
    Path arch;
    arch.MoveTo({20, 7.9375});
    arch.CubicTo({43.75, 49.8125}, {35.375, 46.3125}, {26.125, 9.1875});
    arch.Close();
    for (const auto rule : {FillRule::WINDING, FillRule::EVEN_ODD}) {
        Require(
            arch.Contains({34.193f, 35.351f}, rule) && !arch.Contains({34.1929f, 35.351f}, rule) &&
                arch.Contains({34.25f, 35.351f}, rule),
            "Cubic hit testing distinguishes the boundary band from the exterior");
    }
    Path outline;
    outline.MoveTo({4, 4});
    outline.LineTo({21, 5});
    outline.LineTo({19, 13});
    outline.LineTo({11, 10});
    outline.LineTo({6, 17});
    Require(
        outline.Contains({11, 10}) && !outline.Contains({3, 3}), "Implicitly closed path hit test");
    const auto bounds = outline.Bounds();
    Require(
        bounds && bounds->x_ == 4 && bounds->width_ == 17 && bounds->height_ == 13,
        "Tight segment bounds");
    Image  image(32, 32);
    Canvas canvas(image);
    auto   paint = FillPaint(0xffffffff);
    paint.SetAntialias(false);
    canvas.Draw(outline, paint);
    Require(
        image.Row(10)[10] == 0xffffffff && image.Row(10)[11] == 0 &&
            image.Row(10)[12] == 0xffffffff,
        "Open concave path retains its one-pixel notch");
    canvas.Clear();
    paint.SetAntialias(true);
    canvas.DrawRect({5.25, 5.75, 10.5, 9.5}, paint);
    Require(
        image.Pixels()[6 * 32 + 5] == 0xc0c0c0c0 && image.Pixels()[5 * 32 + 5] == 0x30303030,
        "Rectangle edge and corner coverage");
    Path rect;
    rect.AddRectangle({21, 5}, 3, 6);
    Require(
        outline.Combine(rect, PathOperation::INTERSECTION).Commands().empty(),
        "Touching control bounds have no shared area");
    rect.AddRectangle({6, 6}, 2, 2);
    Require(
        outline.Combine(rect, PathOperation::INTERSECTION).Contains({7, 7}),
        "Overlapping control bounds retain the intersection");
    Path ring;
    ring.AddRectangle({0, 0}, 8, 8);
    ring.AddRectangle({2, 2}, 4, 4);
    Require(
        ring.Contains({4, 4}) && !ring.Contains({4, 4}, FillRule::EVEN_ODD) &&
            ring.Contains({2, 3}, FillRule::EVEN_ODD),
        "Winding and parity hit tests include boundary points");
    StrokeStyle style;
    style.width_ = 2;
    Path line;
    line.MoveTo({0, 4});
    line.LineTo({8, 4});
    Require(
        line.ContainsStroke({2, 4.5}, style) && !line.ContainsStroke({2, 6}, style),
        "Expanded stroke hit test");
}

/**
 * @brief Verifies bulk construction with empty, self-borrowed and invalid vertex ranges.
 */
void TestPolygonConstruction() {
    Path path;
    path.AddPolygon({});
    Require(path.Commands().empty(), "Empty polygon");
    path.MoveTo({1, 2});
    path.CubicTo({4, 5}, {8, 3}, {2, 9});
    Path expected = path;
    expected.MoveTo({4, 5});
    expected.LineTo({8, 3});
    expected.LineTo({2, 9});
    expected.Close();
    path.AddPolygon(path.Commands().back().points_);
    Require(
        std::ranges::equal(expected.Commands(), path.Commands()),
        "Polygon borrows its own command points");
#if !defined(XOS_PICASSO_NO_EXCEPTIONS)
    const std::array<Point, 2> invalid{
        {{1, 1}, {1048577, 3}}
    };
    bool rejected = false;
    try {
        path.AddPolygon(invalid);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(
        rejected && std::ranges::equal(expected.Commands(), path.Commands()),
        "Invalid polygon preserves geometry");
#endif
}

/**
 * @brief Sample retained cubic boundaries at a common precision after independent splitting.
 * @param source Original operand or combined outline.
 * @return Independent double precision ray classifier with retained line segments.
 */
auto ProbeOutline(const Path& source) {
    /*
     * Path::Contains snaps to 1/256. Splitting before snapping changes boundary pixels.
     */
    return [edges = Detail::FlattenPath(source, 1.0 / 65536), fallback = source.ResolveFillRule()](
               Point point, FillRule rule = FillRule::PATH) {
        if (rule == FillRule::PATH) {
            rule = fallback;
        }
        int winding = 0;
        for (const auto& contour : edges) {
            auto a = contour.points_.back();
            for (const auto b : contour.points_) {
                if ((a.y_ > point.y_) != (b.y_ > point.y_) &&
                    a.x_ + (b.x_ - a.x_) * (point.y_ - a.y_) / (b.y_ - a.y_) > point.x_) {
                    winding += b.y_ > a.y_ ? 1 : -1;
                }
                a = b;
            }
        }
        return rule == FillRule::WINDING ? winding != 0 : winding % 2 != 0;
    };
}

/**
 * @brief Verify translated opaque spans on padded rows, including a clipped placement.
 */
void TestBinaryTiles() {
    Image  image(73, 41);
    Canvas canvas(image);
    Path   path;
    path.AddRectangle({-3, 1}, 17, 16);
    path.AddRectangle({2, 4}, 7, 8);
    Paint paint;
    paint.SetAntialias(false);
    paint.SetFillRule(FillRule::EVEN_ODD);
    paint.SetColor(0xffcc7700);
    canvas.Clear(0xff0000ff);
    for (const int offset : {1, 23, 45, 66}) {
        canvas.Draw(path, {double(offset), 3}, paint);
    }
    for (int y = 0; y < image.Height(); ++y) {
        for (int x = 0; x < image.Width(); ++x) {
            bool covered = false;
            for (const int offset : {1, 23, 45, 66}) {
                const int local = x - offset;
                covered |= y >= 4 && y < 20 && local >= -3 && local < 14 &&
                           !(local >= 2 && local < 9 && y >= 7 && y < 15);
            }
            Require(
                image.Row(y)[x] == (covered ? 0xffcc7700u : 0xff0000ffu), "Opaque binary spans");
        }
    }
}

/**
 * @brief Check all operations on overlapping, identical and tangent cubic circles.
 */
void TestCurveOperations() {
    Path first, second;
    first.Arc({0, 0}, 10, 0, 2 * std::numbers::pi);
    second.Arc({10, 0}, 10, 0, 2 * std::numbers::pi);
    first.Close();
    second.Close();
    const auto curved = [](const PathCommand& command) { return command.verb_ == PathVerb::CUBIC; };
    for (const auto operation :
         {PathOperation::UNION,
          PathOperation::INTERSECTION,
          PathOperation::DIFFERENCE,
          PathOperation::REVERSE_DIFFERENCE,
          PathOperation::XOR}) {
        const auto path = first.Combine(second, operation);
        Require(std::ranges::any_of(path.Commands(), curved), "Cubic arcs survive crossings");
        const auto outline = ProbeOutline(path);
        for (int y = -11; y <= 11; ++y) {
            for (int x = -11; x <= 21; ++x) {
                const Point  point{x + 0.31, y + 0.25};
                const double a = std::hypot(point.x_, point.y_);
                const double b = std::hypot(point.x_ - 10, point.y_);
                /*
                 * Cubic circle approximations deviate slightly from an exact circle.
                 */
                if (std::min(std::abs(a - 10), std::abs(b - 10)) > 0.004) {
                    const bool inside = operation == PathOperation::UNION ? a < 10 || b < 10
                                        : operation == PathOperation::INTERSECTION
                                            ? a < 10 && b < 10
                                        : operation == PathOperation::XOR ? (a < 10) != (b < 10)
                                        : operation == PathOperation::DIFFERENCE ? a < 10 && b > 10
                                                                                 : b < 10 && a > 10;
                    Require(outline(point) == inside, "Cubic circle interiors");
                }
            }
        }
    }
    Require(first.Combine(first, PathOperation::XOR).Commands().empty(), "Coincident XOR");
    const auto same = first.Combine(first, PathOperation::UNION);
    Require(std::ranges::any_of(same.Commands(), curved), "Coincident cubic union");
    second.Clear();
    second.Arc({20, 0}, 10, 0, 2 * std::numbers::pi);
    Require(first.Combine(second, PathOperation::INTERSECTION).Commands().empty(), "Tangency");
}

/**
 * @brief Probe changing cubic operands, including self-intersections and loops.
 */
void TestChangingCurves() {
    /*
     * Use deterministic integer controls and independent finely subdivided ray tests.
     */
    std::mt19937 engine(421);
    const auto   point = [&]() { return Point{double(engine() % 51), double(engine() % 51)}; };
    for (unsigned i = 0; i < 32; ++i) {
        Path a, b;
        for (auto* path : {&a, &b}) {
            const auto start = point();
            const auto c1 = point(), c2 = point(), end = point(), c3 = point(), c4 = point();
            path->MoveTo(start);
            path->CubicTo(c1, c2, end);
            path->CubicTo(c3, c4, start);
            path->Close();
        }
        const auto first = ProbeOutline(a), second = ProbeOutline(b);
        for (auto op : {PathOperation::INTERSECTION, PathOperation::UNION, PathOperation::XOR}) {
            const auto result =
                ProbeOutline(a.Combine(b, op, FillRule::WINDING, FillRule::EVEN_ODD));
            for (int y = 1; y < 51; y += 5) {
                for (int x = 1; x < 51; x += 5) {
                    const Point p{x + 0.194, y + 0.351};
                    const bool  left = first(p), right = second(p, FillRule::EVEN_ODD);
                    const bool  expected = op == PathOperation::INTERSECTION ? left && right
                                           : op == PathOperation::UNION      ? left || right
                                                                             : left != right;
                    Require(result(p) == expected, "Changing cubic interiors");
                }
            }
        }
    }
}

/**
 * @brief Verifies independent fill classifications and all five set predicates on a grid.
 */
void TestBooleanFixtures() {
    /*
     * Independent integer Bernstein subdivision of the original commands
     * at all 3600 probe positions, before any scan conversion.
     */
    constexpr std::array<std::array<std::uint64_t, 4>, 2> expected{
        {{0x4c5e7ebf15c771cdull,
          0xec948f486494dfedull,
          0x7904ca5b2c8d39e4ull,
          0x7904ca5b2c8d39e4ull},
         {0x705e44e7fc5450edull,
          0xaa588967caf5bb8bull,
          0xc70488d0e9f93e98ull,
          0xc70488d0e9f93e98ull}}
    };
    constexpr std::array rules{FillRule::WINDING, FillRule::EVEN_ODD};
    constexpr std::array operations{
        PathOperation::UNION,
        PathOperation::INTERSECTION,
        PathOperation::XOR,
        PathOperation::DIFFERENCE,
        PathOperation::REVERSE_DIFFERENCE};

    /**
     * @brief Returns the fixed subpixel probe for one grid position.
     */
    const auto probe = [](std::size_t i) {
        return Point{(i % 60) * 0.5 + 0.193, (i / 60) * 0.5 + 0.267};
    };
    for (const bool curves : {false, true}) {
        Path first;
        first.MoveTo({2, 2});
        if (curves) {
            first.CubicTo({28, 1}, {-3, 20}, {27, 23});
        } else {
            first.LineTo({27, 23});
        }
        first.LineTo({24, 2});
        first.LineTo({2, 22});
        first.Close();
        first.AddRectangle({8, 5}, 11, 12);
        Path second;
        second.MoveTo({4, 7});
        second.LineTo({28, 8});
        if (curves) {
            second.CubicTo({13, 31}, {14, -3}, {5, 24});
        } else {
            second.LineTo({5, 24});
        }
        second.LineTo({16, 3});
        second.Close();
        std::array<std::array<bool, 3600>, 4> interior{};
        for (unsigned n = 0; n < interior.size(); ++n) {
            const auto&   path = n < 2 ? first : second;
            std::uint64_t hash = 14695981039346656037ull;
            for (std::size_t i = 0; i < interior[n].size(); ++i) {
                interior[n][i] = path.Contains(probe(i), rules[n % 2]);
                hash           = (hash ^ interior[n][i]) * 1099511628211ull;
            }
            Require(hash == expected[curves][n], "Fixed fill-rule classifications");
        }
        /*
         * The independent hashes above validate the continuous input classifications.
         * Re-evaluate both inputs and output at the same fine precision for split curves.
         */
        const auto continuous = interior;
        if (curves) {
            for (unsigned n = 0; n < interior.size(); ++n) {
                const auto outline = ProbeOutline(n < 2 ? first : second);
                for (std::size_t i = 0; i < interior[n].size(); ++i) {
                    interior[n][i] = outline(probe(i), rules[n % 2]);
                }
            }
        }
        for (unsigned ar = 0; ar < 2; ++ar) {
            for (unsigned br = 0; br < 2; ++br) {
                for (unsigned op = 0; op < operations.size(); ++op) {
                    const auto combined =
                        first.Combine(second, operations[op], rules[ar], rules[br]);
                    const auto simple =
                        TryCombineSimplePaths(first, second, operations[op], rules[ar], rules[br]);
                    Require(
                        simple && !*Benchmark::Topology::Violation(*simple),
                        "Simple boolean fixtures have no repeated junctions or crossings");
                    const auto result = ProbeOutline(combined);
                    for (std::size_t i = 0; i < interior[0].size(); ++i) {
                        const bool       a = interior[ar][i];
                        const bool       b = interior[2 + br][i];
                        const std::array truth{a || b, a && b, a != b, a && !b, b && !a};
                        const bool       u = continuous[ar][i], v = continuous[2 + br][i];
                        const std::array expectedHit{u || v, u && v, u != v, u && !v, v && !u};
                        Require(
                            combined.Contains(probe(i)) == expectedHit[op] &&
                                simple->Contains(probe(i)) == expectedHit[op],
                            "Continuous boolean membership matches the operand truth table");
                        Require(
                            (curves ? result(probe(i)) : combined.Contains(probe(i))) == truth[op],
                            "Boolean result matches the classified operands");
                    }
                }
            }
        }
    }
}

/**
 * @brief Compares shadows clipped after translation with a larger transparent reference surface.
 */
void TestShadowEdges() {
    Image input(7, 6);
    input.Pixels()[0]  = 0xff0000ff;
    input.Pixels()[6]  = 0x90900000;
    input.Pixels()[35] = 0xb00000b0;
    input.Pixels()[41] = 0xff004400;
    constexpr int pad  = 16;
    Image         large(input.Width() + 2 * pad, input.Height() + 2 * pad);
    Canvas(large).DrawImage(input, {pad, pad});
    for (const double sigma : {0.0, 1.0, 3.0}) {
        auto alpha = GaussianBlur(sigma).Apply(large);
        for (auto& pixel : alpha->Pixels()) {
            pixel &= 0xff000000;
        }
        for (const Point offset : {
                 Point{   0,    0},
                 Point{   3,    2},
                 Point{  -3,   -2},
                 Point{1.25, -1.5},
                 Point{-1.5, 2.25}
        }) {
            Image  expected(large.Width(), large.Height());
            Canvas writer(expected);
            writer.DrawImage(*alpha, offset);
            writer.DrawImage(input, {pad, pad});
            const auto actual = DropShadow(offset, sigma, 0xff000000).Apply(input);
            for (int y = 0; y < input.Height(); ++y) {
                for (int x = 0; x < input.Width(); ++x) {
                    Require(
                        actual->Pixels()[y * input.Width() + x] ==
                            expected.Pixels()[(y + pad) * expected.Width() + x + pad],
                        "Shadow translation retains the exterior blur halo");
                }
            }
        }
    }
}

/**
 * @brief Checks inversion for every premultiplied channel value and a partial-overlap copy.
 */
void TestInversion() {
    Image input(257, 256);
    Image target(257, 256);
    for (unsigned a = 0; a < 256; ++a) {
        for (unsigned x = 0; x < 257; ++x) {
            const unsigned c            = x % (a + 1);
            input.Pixels()[a * 257 + x] = (a << 24) | (c << 16) | ((a - c) << 8) | c;
        }
    }
    ColorFilter::Invert().Apply(input, target);
    for (unsigned i = 0; i < input.Pixels().size(); ++i) {
        const auto a = input.Pixels()[i] >> 24;
        const auto c = input.Pixels()[i] & 255;
        Require(
            target.Pixels()[i] == ((a << 24) | ((a - c) << 16) | (c << 8) | (a - c)),
            "Exact premultiplied inversion");
    }
    for (const double amount : {1.0 / 256, 0.25, 0.75, 1.25, 2.0, 16.0}) {
        ColorFilter::Saturation(amount).Apply(input, target);
        for (std::size_t i = 0; i < input.Pixels().size(); ++i) {
            const auto   original = input.Pixels()[i];
            const double a        = original >> 24;
            const auto   r        = (original >> 16) & 255;
            const auto   g        = (original >> 8) & 255;
            const auto   b        = original & 255;
            const double luma     = (54 * r + 183 * g + 19 * b) / 256.0;

            /**
             * @brief Independently evaluates and rounds one premultiplied saturation channel.
             */
            const auto color = [&](unsigned c) {
                return static_cast<unsigned>(
                    std::round(std::clamp(luma + amount * (c - luma), 0.0, a)));
            };
            const auto expected =
                (original & 0xff000000u) | (color(r) << 16) | (color(g) << 8) | color(b);
            Require(
                target.Pixels()[i] == expected, "Saturation preserves full intermediate precision");
        }
    }
    std::array<std::uint32_t, 18> storage{};
    auto source = Platform::CreateCanvas(17, 1, std::span(storage).first(17));
    auto output = Platform::CreateCanvas(17, 1, std::span(storage).last(17));
    for (unsigned i = 0; i < 17; ++i) {
        storage[i] = 0xff000000u + i;
    }
    output.DrawMask(source.Target(), {}, FillPaint(0xffffffff));
    Require(
        std::ranges::all_of(std::span(storage).last(17), [](auto v) { return v == 0xffffffff; }),
        "Partially overlapping external mask");
}

/**
 * @brief Compare two-contour monotone fills with the unrestricted band sweep.
 * @throws std::runtime_error If an edge or integration boundary changes.
 * @throws std::bad_alloc On contour or band allocation failure.
 */
void TestNestedBands() {
    /*
     * Reverse each contour independently and swap input order. Moving the
     * middle vertex outward exercises exact contact and crossing fallback.
     */
    for (unsigned flags = 0; flags < 8; ++flags) {
        for (double x : {6., 0., -4.}) {
            std::array<Point, 6> outer{
                {{0, 0}, {32, 0}, {32, 14}, {32, 32}, {0, 32}, {0, 14}}
            };
            std::array<Point, 6> inner{
                {{8, 4}, {24, 4}, {26, 10}, {24, 28}, {8, 28}, {x, 10}}
            };
            if (flags & 1) {
                std::ranges::reverse(outer);
            }
            if (flags & 2) {
                std::ranges::reverse(inner);
            }
            if (flags & 4) {
                std::swap(outer, inner);
            }
            Path path;
            for (const auto& ring : {outer, inner}) {
                path.MoveTo(ring.front());
                for (const auto& point : std::span(ring).subspan(1)) {
                    path.LineTo(point);
                }
                path.Close();
            }
            /*
             * A horizontal third contour contributes no edges but prevents
             * the two-contour shortcut from serving as its own oracle.
             */
            Path general = path;
            general.MoveTo({40, 0});
            general.LineTo({44, 0});
            general.LineTo({42, 0});
            general.Close();
            for (auto rule : {FillRule::EVEN_ODD, FillRule::WINDING}) {
                const auto actual =
                    Detail::Tessellate(path, nullptr, PathOperation::UNION, rule, rule, 0.1);
                const auto expected =
                    Detail::Tessellate(general, nullptr, PathOperation::UNION, rule, rule, 0.1);
                Require(actual.size() == expected.size(), "Nested band count");
                for (std::size_t i = 0; i < actual.size(); ++i) {
                    const auto& a = actual[i];
                    const auto& b = expected[i];
                    Require(
                        a.top_ == b.top_ && a.bottom_ == b.bottom_ && a.top_left_ == b.top_left_ &&
                            a.top_right_ == b.top_right_ && a.bottom_left_ == b.bottom_left_ &&
                            a.bottom_right_ == b.bottom_right_,
                        "Nested band geometry");
                }
            }
        }
    }
}

/**
 * @brief Verify tolerance, phase continuity and isolation of analytic junction handling.
 * @throws std::runtime_error If a junction moves outside its error budget or affects another loop.
 */
void TestCoverageJunctions() {
    /*
     * Sweep a quarter-pixel midpoint in both positive and negative device
     * space. The curve's exact closing point is also the next line's origin.
     */
    constexpr double             kStep = 1.0 / 65536.0;
    std::vector<Detail::Contour> contours;
    for (double tolerance : {kStep, 0.01, 0.1, 0.5}) {
        for (double boundary : {-1.125, 0.125, 8.375}) {
            double previous = 0.0;
            for (int index = -320; index <= 32; ++index) {
                const double height = boundary + index * kStep;
                Path         path;
                path.MoveTo({0, height});
                path.QuadraticTo({1, height + 2}, {2, height});
                path.CubicTo({1, height - 1}, {0, height - 1}, {0, height});
                path.Close();
                path.LineTo({3, height});
                path.AddRectangle({4, height}, 2, 0.03125);
                Detail::FlattenPath(path, tolerance, contours, Detail::CurveSampling::COVERAGE);
                Require(contours.size() == 3, "Independent contours after close");

                /*
                 * The maximum slope in the transition is one plus the total
                 * correction across one 1/256 pixel step, at most 33.
                 */
                const auto&  loop   = contours.front().points_;
                const double placed = loop.front().y_;
                Require(
                    placed == loop.back().y_ &&
                        std::abs(placed - height) <= tolerance * 0.5 + 1e-12,
                    "Shared endpoints respect the sampling budget");
                if (index > -320) {
                    Require(
                        placed > previous && placed - previous <= 33 * kStep + 1e-12,
                        "A moving junction must remain continuous and ordered");
                }
                previous = placed;
                Require(
                    contours[1].points_.front().y_ == height &&
                        contours[2].points_.front().y_ == height &&
                        contours[2].points_[2].y_ == height + 0.03125,
                    "Linear contours retain their exact heights");
                if (index == 0) {
                    const auto original = Detail::FlattenPath(path, tolerance);
                    Require(
                        original.front().points_.front().y_ == height,
                        "Coverage placement never changes vector geometry");
                }
            }
        }
    }
}

/**
 * @brief Check the geometric error of both coverage subdivision strategies.
 * @throws std::runtime_error If a curve sample falls outside the requested error band.
 */
void TestCoverageCubics() {
    std::mt19937                 random(4821);
    std::vector<Detail::Contour> contours;
    for (int trial = 0; trial < 256; ++trial) {
        std::array<Point, 4> controls;
        for (auto& point : controls) {
            point.x_ = static_cast<int>(random() % 8193) / 32.0 - 128;
            point.y_ = static_cast<int>(random() % 8193) / 32.0 - 128;
        }
        if (trial % 4 == 0) {
            controls[3] = controls[0];
        } else if (trial % 4 == 1) {
            controls[1] = controls[0];
        }
        Path path;
        path.MoveTo(controls[0]);
        path.CubicTo(controls[1], controls[2], controls[3]);
        for (const double tolerance : {0.01, 0.1, 0.5, 2.0}) {
            Detail::FlattenPath(path, tolerance, contours, Detail::CurveSampling::COVERAGE);
            Require(contours.size() == 1, "Cubic coverage contour count");
            const auto& line = contours.front().points_;
            /*
             * Evaluate the original curve by de Casteljau interpolation,
             * independently of the polynomial used for uniform sampling.
             * A zero chord can still represent a valid endpoint.
             */
            for (int sample = 0; sample <= 128; ++sample) {
                const double t      = sample / 128.0;
                auto         points = controls;
                for (int count = 3; count > 0; --count) {
                    for (int i = 0; i < count; ++i) {
                        points[i].x_ = std::lerp(points[i].x_, points[i + 1].x_, t);
                        points[i].y_ = std::lerp(points[i].y_, points[i + 1].y_, t);
                    }
                }
                bool covered = false;
                for (std::size_t i = 1; i < line.size(); ++i) {
                    const double x      = points[0].x_ - line[i - 1].x_;
                    const double y      = points[0].y_ - line[i - 1].y_;
                    const double dx     = line[i].x_ - line[i - 1].x_;
                    const double dy     = line[i].y_ - line[i - 1].y_;
                    const double length = dx * dx + dy * dy;
                    const double u  = length ? std::clamp((x * dx + y * dy) / length, 0.0, 1.0) : 0;
                    const double ex = x - u * dx, ey = y - u * dy;
                    if (ex * ex + ey * ey <= tolerance * tolerance) {
                        covered = true;
                        break;
                    }
                }
                Require(covered, "Cubic coverage tolerance");
            }
        }
    }
}

/**
 * @brief Clip a convex polygon against a counterclockwise triangle for area verification.
 * @param polygon Convex vertices in traversal order, replaced with their intersection.
 * @param triangle Three vertices with positive signed area in numeric coordinates.
 * @throws std::bad_alloc If the clipped polygon cannot grow.
 */
void ClipToTriangle(std::vector<Point>& polygon, const std::array<Point, 3>& triangle) {
    /*
     * Intersect each directed half-plane independently of the renderer's
     * scan conversion. A sign change locates the intersection by linearity.
     */
    Point a = triangle.back();
    for (Point b : triangle) {
        if (polygon.empty()) {
            return;
        }

        /**
         * @brief Compute signed area relative to the clipping edge.
         * @param point Candidate polygon vertex.
         * @return Nonnegative inside the current half-plane.
         */
        const auto side = [&](Point point) {
            return (b.x_ - a.x_) * (point.y_ - a.y_) - (b.y_ - a.y_) * (point.x_ - a.x_);
        };
        std::vector<Point> clipped;
        Point              previous = polygon.back();
        double             last     = side(previous);
        for (Point next : polygon) {
            const double current = side(next);
            if ((last < 0) != (current < 0)) {
                const double t = last / (last - current);
                clipped.push_back(
                    {std::lerp(previous.x_, next.x_, t), std::lerp(previous.y_, next.y_, t)});
            }
            if (current >= 0) {
                clipped.push_back(next);
            }
            previous = next;
            last     = current;
        }
        polygon.swap(clipped);
        a = b;
    }
}

/**
 * @brief Check the thin leading edge of a reverse difference against exact pixel areas.
 * @throws std::runtime_error If the CPU loses coverage or shades the wrong side of an edge.
 */
void TestReverseDifferenceArea() {
    /*
     * Stress case 9336 leaves a short edge whose ends share a quarter-pixel
     * scan row. Both triangles below are ordered with positive signed area.
     */
    constexpr std::array left{
        Point{11.6875,    59.5},
        Point{ 3.3125,  6.9375},
        Point{11.0625, 39.4375}
    };
    constexpr std::array right{
        Point{ 5.4375, 16.9375},
        Point{51.4375,   48.25},
        Point{  48.75,  60.375}
    };
    Path a, b;
    a.AddPolygon(left);
    b.AddPolygon(right);
    const auto result = CombinePaths(a, b, PathOperation::REVERSE_DIFFERENCE);
    Image      image(64, 64);
    Canvas(image).Draw(result, FillPaint(0xffffffff));

    /**
     * @brief Integrate one convex clipped polygon using the shoelace formula.
     * @param vertices Ordered points in the current pixel.
     * @return Unsigned area in square pixels, zero for an empty intersection.
     */
    const auto area = [](const std::vector<Point>& vertices) {
        double twice = 0;
        if (!vertices.empty()) {
            Point previous = vertices.back();
            for (Point next : vertices) {
                twice += previous.x_ * next.y_ - previous.y_ * next.x_;
                previous = next;
            }
        }
        return std::abs(twice) * 0.5;
    };

    /*
     * Subtract the overlap of the original operands in each unit square.
     * No boolean output coordinates enter the expected coverage.
     */
    for (int y = 0; y < image.Height(); ++y) {
        for (int x = 0; x < image.Width(); ++x) {
            const double       u = x, v = y;
            std::vector<Point> pixel{
                {    u,     v},
                {u + 1,     v},
                {u + 1, v + 1},
                {    u, v + 1}
            };
            ClipToTriangle(pixel, right);
            const double whole = area(pixel);
            ClipToTriangle(pixel, left);
            const int expected = static_cast<int>(std::lround(255 * (whole - area(pixel))));
            const int actual   = static_cast<int>(image.Row(y)[x] >> 24);
            Require(std::abs(actual - expected) <= 1, "Reverse difference analytic coverage");
        }
    }
}

/**
 * @brief Checks exact unit-square coverage and transparent contour cancellation.
 */
void TestAntialias() {
    Image image(4, 4);
    Path  rectangle;
    rectangle.AddRectangle({0.5, 0.5}, 1.0, 1.0);
    Canvas(image).Draw(rectangle, FillPaint(0xffffffff));
    for (std::size_t index = 0; index < image.Pixels().size(); ++index) {
        const bool painted = index % 4 < 2 && index / 4 < 2;
        Require(
            image.Pixels()[index] == (painted ? 0x40404040u : 0u),
            "Quarter-pixel analytic rectangle coverage");
    }

    /*
     * The hypotenuse cuts three pixels in half. This also checks a ramp
     * across the end of one row and into the next row.
     */
    Path triangle;
    triangle.MoveTo({0.0, 0.0});
    triangle.LineTo({3.0, 0.0});
    triangle.LineTo({0.0, 3.0});
    Canvas(image).Clear();
    Canvas(image).Draw(triangle, FillPaint(0xffffffff));
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            const auto actual   = image.Pixels()[static_cast<std::size_t>(4 * y + x)];
            const auto expected = x + y < 2 ? 0xffffffffu : x + y == 2 ? 0x80808080u : 0u;
            Require(actual == expected, "Triangle analytic coverage");
        }
    }

    /*
     * An open, self-intersecting bowtie requires a crossing event in its interior.
     */
    Path crossing;
    crossing.MoveTo({0.0, 0.0});
    crossing.LineTo({4.0, 4.0});
    crossing.LineTo({0.0, 4.0});
    crossing.LineTo({4.0, 0.0});
    Canvas(image).Clear();
    Canvas(image).Draw(crossing, FillPaint(0xffffffff, FillRule::EVEN_ODD));
    Require(
        image.Pixels()[1] == 0xffffffff && image.Pixels()[4] == 0 &&
            image.Pixels()[5] == 0x80808080,
        "Self-intersection against implicit closure");
}

/**
 * @brief Checks fill-rule differences and curved set operations.
 */
void TestPaths() {
    Image image(10, 8);
    Path  first;
    Path  second;
    first.AddRectangle({0.0, 0.0}, 6.0, 6.0);
    second.AddRectangle({4.0, 2.0}, 6.0, 6.0);

    /*
     * Areas of the rectangles and overlap are 36, 36 and 8 pixels.
     */
    constexpr std::array operations{
        PathOperation::UNION,
        PathOperation::INTERSECTION,
        PathOperation::DIFFERENCE,
        PathOperation::XOR,
        PathOperation::REVERSE_DIFFERENCE};
    constexpr std::array counts{64, 8, 28, 56, 28};
    for (std::size_t index = 0; index < operations.size(); ++index) {
        Canvas(image).Clear();
        Canvas(image).Draw(CombinePaths(first, second, operations[index]), FillPaint(0xffffffff));
        Require(
            std::ranges::count(image.Pixels(), 0xffffffffu) == counts[index],
            "Filled area after aligned rectangle boolean");
    }

    first.AddRectangle({1.0, 1.0}, 4.0, 4.0);
    Canvas(image).Clear();
    Canvas(image).Draw(first, FillPaint(0xffffffff, FillRule::WINDING));
    Require(image.Pixels()[22] == 0xffffffffu, "Winding fills same-direction contours");
    Canvas(image).Clear();
    Canvas(image).Draw(first, FillPaint(0xffffffff, FillRule::EVEN_ODD));
    Require(image.Pixels()[22] == 0, "Even-odd creates a hole");

    /*
     * Intersect a closed cubic lens with its entire bounding box.
     * Repainting the boolean output must give the same raster as the input lens.
     */
    Path lens;
    lens.MoveTo({0.0, 4.0});
    lens.CubicTo({0.0, 0.0}, {10.0, 0.0}, {10.0, 4.0});
    lens.CubicTo({10.0, 8.0}, {0.0, 8.0}, {0.0, 4.0});
    lens.Close();
    first.Clear();
    first.AddRectangle({0.0, 0.0}, 10.0, 8.0);
    Image reference(image.Width(), image.Height());
    Canvas(reference).Draw(lens, FillPaint(0xffffffff));
    Canvas(image).Clear();
    Canvas(image).Draw(
        CombinePaths(first, lens, PathOperation::INTERSECTION), FillPaint(0xffffffff));
    Require(std::ranges::equal(image.Pixels(), reference.Pixels()), "Curved path intersection");

    Canvas(image).Clear();
    Canvas(image).Draw(CombinePaths(lens, lens, PathOperation::XOR), FillPaint(0xffffffff));
    Require(
        std::ranges::all_of(image.Pixels(), [](auto pixel) { return pixel == 0; }),
        "Coincident cubic boundaries cancel under XOR");
}

/**
 * @brief Check half-covered samples across integer translations and coordinate exponents.
 * @details The crossing contour from seed 4434 splits the sample at (60.5, 27.5)
 * into equal areas. Cached and translated outlines must round the same way.
 */
void TestCoverageTies() {
    Path path;
    path.MoveTo({33, 15});
    path.LineTo({99, 45});
    path.LineTo({99, 15});
    path.LineTo({33, 45});
    path.Close();
    for (int shift : {-32, 0, 3, 512, 8192, 1048400}) {
        /*
         * Limit the writer to one pixel so no large surface allocation is needed.
         */
        const auto placed   = TransformPath(path, {.tx_ = double(shift)});
        unsigned   coverage = 0;
        Detail::RasterizePath(
            placed,
            {shift + 60, 27, shift + 61, 28},
            FillRule::WINDING,
            Antialias::GRAY,
            0.1,
            &coverage,
            [](void* data, PixelRect, unsigned weight) {
                *static_cast<unsigned*>(data) += weight;
            });
        Require(coverage == 128, "Half coverage is invariant under pixel translations");
    }
    Require(
        Detail::QuantizeCoverage(0.5 - 1e-8) == 127 && Detail::QuantizeCoverage(0.5 + 1e-8) == 128,
        "Distinct areas retain their nearest coverage byte");
}

/**
 * @brief Check a dashed circle whose overlapping round caps can defeat curve stitching.
 * @details Seed 3 crosses the top of the target. Independent fill and stroke
 * passes locate the interior and exterior without invoking the union solver.
 */
void TestCoincidentStrokeUnion() {
    /*
     * The partially transparent ink exposes duplicate shading where a dash
     * crosses the filled interior. Opaque reference passes test membership.
     */
    Path circle;
    circle.Arc({73, 13.5}, 24.25, 0.125, 2 * std::numbers::pi);
    circle.Close();
    constexpr std::array dashes{4.0, 1.0, 2.0, 3.0};
    StrokeStyle          style;
    style.width_       = 5.5;
    style.cap_         = LineCap::ROUND;
    style.join_        = LineJoin::MITER;
    style.dashes_      = dashes;
    style.dash_offset_ = -3.25;
    auto paint         = StrokePaint(0xffffffff, style);
    paint.SetTolerance(0.1);
    paint.SetAntialias(false);
    Image  expected(137, 97), actual(137, 97);
    Canvas reference(expected);
    reference.Draw(circle, paint);
    paint.SetStyle(PaintStyle::FILL);
    reference.Draw(circle, paint);
    paint.SetStyle(PaintStyle::FILL_AND_STROKE);
    paint.SetOpacity(127);
    Canvas(actual).Draw(circle, paint);

    /*
     * Skip samples within one pixel of a transition, where the independent
     * strokes and the bounded-error sweep may resolve a different edge tie.
     */
    for (int y = 1; y + 1 < expected.Height(); ++y) {
        for (int x = 1; x + 1 < expected.Width(); ++x) {
            const auto pixel = expected.Row(y)[x];
            const auto alpha = actual.Row(y)[x] >> 24;
            Require(alpha == 0 || alpha == 127, "Stroke union shades each pixel at most once");
            if (pixel == expected.Row(y)[x - 1] && pixel == expected.Row(y)[x + 1] &&
                pixel == expected.Row(y - 1)[x] && pixel == expected.Row(y + 1)[x]) {
                Require(
                    alpha == (pixel ? 127u : 0u), "Dashed union preserves interior and exterior");
            }
        }
    }
}

/**
 * @brief Checks cap geometry, outside corners, dash phase and boolean stroke boundaries.
 */
void TestStroke() {
    Image image(12, 10);
    Path  line;
    line.MoveTo({2.0, 3.0});
    line.LineTo({8.0, 3.0});
    StrokeStyle style;
    style.width_ = 2.0;
    Canvas(image).Draw(line, StrokePaint(0xffffffff, style));
    Require(
        image.Pixels()[26] == 0xffffffff && image.Pixels()[25] == 0 && image.Pixels()[32] == 0,
        "Butt cap clips to centerline endpoints");
    style.cap_ = LineCap::SQUARE;
    Canvas(image).Clear();
    Canvas(image).Draw(line, StrokePaint(0xffffffff, style));
    Require(
        image.Pixels()[25] == 0xffffffff && image.Pixels()[32] == 0xffffffff,
        "Square cap adds half a line width");
    style.cap_ = LineCap::ROUND;
    Canvas(image).Clear();
    Canvas(image).Draw(line, StrokePaint(0xffffffff, style, 0.005));
    Require(
        (image.Pixels()[25] >> 24) > 190 && (image.Pixels()[25] >> 24) < 210,
        "Round cap approximates analytic circle area");

    /*
     * Dash length and phase are evaluated along the path's actual direction.
     */
    constexpr std::array dashes{2.0, 2.0};
    style.cap_         = LineCap::BUTT;
    style.dashes_      = dashes;
    style.dash_offset_ = -1.0;
    Canvas(image).Clear();
    Canvas(image).Draw(line, StrokePaint(0xffffffff, style));
    Require(
        image.Pixels()[26] == 0 && image.Pixels()[27] == 0xffffffff &&
            image.Pixels()[28] == 0xffffffff && image.Pixels()[29] == 0 &&
            image.Pixels()[30] == 0 && image.Pixels()[31] == 0xffffffff,
        "Dash phase and gaps");

    /*
     * A right angle distinguishes a clipped miter from a full miter.
     */
    Path corner;
    corner.MoveTo({2.0, 6.0});
    corner.LineTo({6.0, 6.0});
    corner.LineTo({6.0, 2.0});
    style.dashes_ = {};
    Canvas(image).Clear();
    Canvas(image).Draw(corner, StrokePaint(0xffffffff, style));
    Require(image.Pixels()[78] == 0xffffffff, "Miter covers outside corner");
    style.miter_limit_ = 1.0;
    Canvas(image).Clear();
    Canvas(image).Draw(corner, StrokePaint(0xffffffff, style));
    Require(image.Pixels()[78] == 0x80808080, "Miter limit falls back to bevel");

    /*
     * An overlapping rectangle union must have no interior edges when stroked.
     */
    Path first;
    Path second;
    first.AddRectangle({1.0, 1.0}, 6.0, 7.0);
    second.AddRectangle({5.0, 1.0}, 6.0, 7.0);
    const auto united = CombinePaths(first, second, PathOperation::UNION);
    Canvas(image).Clear();
    Canvas(image).Draw(united, StrokePaint(0xffffffff, style));
    Require(
        image.Pixels()[53] == 0 && image.Pixels()[55] == 0 && image.Pixels()[48] == 0xffffffff,
        "Boolean result strokes only its outline");
}

/**
 * @brief Verifies gradient sampling and geometric clipping under affine transforms.
 */
void TestGradientAndCanvas() {
    /*
     * Blue and red channels let the expected premultiplied interpolation be read directly.
     */
    constexpr std::array stops{
        ColorStop{1.0, 0xff0000ff},
        ColorStop{0.0, 0xffff0000}
    };
    const auto linear  = Gradient::Linear({0.0, 0.0}, {4.0, 0.0}, stops);
    const auto repeat  = Gradient::Linear({0.0, 0.0}, {4.0, 0.0}, stops, GradientExtend::REPEAT);
    const auto reflect = Gradient::Linear({0.0, 0.0}, {4.0, 0.0}, stops, GradientExtend::REFLECT);
    Require(linear.Sample({2.0, 0.0}) == 0xff800080, "Linear gradient midpoint");
    Require(repeat.Sample({-1.0, 0.0}) == 0xff4000bf, "Negative repeat position");
    Require(reflect.Sample({-1.0, 0.0}) == 0xffbf0040, "Negative reflected position");

    const auto radial = Gradient::Radial({0.0, 0.0}, 0.0, {0.0, 0.0}, 4.0, stops);
    const auto conic  = Gradient::Conic({0.0, 0.0}, 0.0, stops);
    Require(radial.Sample({2.0, 0.0}) == 0xff800080, "Concentric radial gradient");
    Require(conic.Sample({0.0, 1.0}) == 0xffbf0040, "Conic positive turn in image coordinates");

    Image  image(8, 4);
    Canvas canvas(image);
    Path   box;
    box.AddRectangle({0.0, 0.0}, 3.0, 2.0);
    canvas.SetTransform({.tx_ = 1.0, .ty_ = 1.0});
    canvas.Clip(box);
    canvas.Save();
    canvas.SetTransform({.tx_ = 5.0, .ty_ = 1.0});
    canvas.Draw(box, FillPaint(0xffffffff));
    Require(
        std::ranges::all_of(image.Pixels(), [](auto pixel) { return pixel == 0; }),
        "Clip remains in device space after changing transform");
    Require(canvas.Restore() && !canvas.Restore(), "Canvas state stack");
    canvas.Draw(box, FillPaint(linear));
    Require(
        image.Pixels()[8] == 0 && image.Pixels()[9] == linear.Sample({1.5, 1.5}) &&
            image.Pixels()[11] == linear.Sample({3.5, 1.5}) && image.Pixels()[12] == 0,
        "Gradient fill under transformed geometric clip");

    /*
     * A clear paint applies the same fractional geometry coverage as a color paint.
     */
    canvas.ResetClip();
    canvas.SetTransform({});
    auto clear = FillPaint(0);
    clear.SetOperator(BlendOperator::CLEAR);
    Canvas(image).Clear(0xffffffff);
    Path edge;
    edge.AddRectangle({0.5, 0.0}, 1.5, 1.0);
    canvas.Draw(edge, clear);
    Require(
        image.Pixels()[0] == 0x7f7f7f7f && image.Pixels()[1] == 0 &&
            image.Pixels()[2] == 0xffffffff,
        "Porter-Duff clear coverage");

    const auto red = Gradient::Linear(
        {
            0.0, 0.0
    },
        {1.0, 0.0},
        std::array{ColorStop{0.0, 0xffff0000}});
    auto destinationOver = FillPaint(red);
    destinationOver.SetOperator(BlendOperator::DESTINATION_OVER);
    canvas.Draw(edge, destinationOver);
    Require(
        image.Pixels()[1] == 0xffff0000 && image.Pixels()[2] == 0xffffffff,
        "Gradient Porter-Duff destination-over");

    /*
     * A full circular arc approximates a disk and can be appended to itself.
     */
    Path disk;
    disk.Arc({4.0, 2.0}, 1.0, 0.0, 6.283185307179586);
    disk.Close();
    disk.Append(disk);
    Canvas(image).Clear();
    Canvas(image).Draw(disk, FillPaint(0xffffffff, FillRule::EVEN_ODD));
    Require(
        std::ranges::all_of(image.Pixels(), [](auto pixel) { return pixel == 0; }),
        "Path self-append preserves closed cubic arcs");
}

/**
 * @brief Exercises per-paint coverage for rectangles, paths, and strokes.
 */
void TestCoverageModes() {
    Image      image(4, 4);
    Canvas     canvas(image);
    const auto gray   = FillPaint(0xffff0000);
    auto       binary = gray;
    binary.SetAntialias(false);

    /*
     * A small centered rectangle is fully covered in binary mode even when
     * its analytic area is much smaller than half a pixel.
     */
    canvas.DrawRect({0.4, 0.4, 0.2, 0.2}, binary);
    Require(
        image.Pixels()[0] == 0xffff0000 && image.Pixels()[1] == 0 &&
            binary.GetAntialias() == Antialias::NONE,
        "Binary rectangle coverage");
    canvas.Clear();
    canvas.DrawRect({0.4, 0.4, 0.2, 0.2}, gray);
    Require(
        image.Pixels()[0] == 0x0a0a0000 && image.Pixels()[1] == 0, "Analytic rectangle coverage");

    /*
     * The right edge passes through three pixel centers. Rounding each
     * crossing up at a half tie includes all three pixels.
     */
    Path triangle;
    triangle.MoveTo({0.0, 0.0});
    triangle.LineTo({3.0, 0.0});
    triangle.LineTo({0.0, 3.0});
    canvas.Clear();
    canvas.Draw(triangle, binary);
    Require(
        image.Pixels()[2] == 0xffff0000 && image.Pixels()[5] == 0xffff0000 &&
            image.Pixels()[8] == 0xffff0000 && image.Pixels()[3] == 0 && image.Pixels()[6] == 0,
        "Binary diagonal uses the fixed-point edge tie convention");

    canvas.Clear();
    Path narrow;
    narrow.MoveTo({0.5, 1.5});
    narrow.LineTo({3.5, 1.5});
    StrokeStyle style;
    style.width_ = 0.2;
    binary.SetStrokeStyle(style);
    binary.SetStyle(PaintStyle::STROKE);
    canvas.Draw(narrow, binary);
    Require(
        image.Pixels()[5] == 0xffff0000, "Binary stroking uses current coverage and line settings");
}

/**
 * @brief Verifies isolated opacity, nested state restoration, and root-space gradients.
 */
void TestLayers() {
    Image  image(8, 6);
    Canvas canvas(image);
    Paint  group;
    group.SetOpacity(128);
    const auto red = FillPaint(0xffff0000);

    /*
     * Overlap is resolved inside the layer before the group opacity is applied.
     */
    canvas.SetTransform({.tx_ = 2, .ty_ = 1});
    canvas.SaveLayer({0, 0, 4, 3}, group);
    canvas.DrawRect({0, 0, 2, 2}, red);
    canvas.Save();
    canvas.Concat({.tx_ = 1});
    canvas.DrawRect({0, 0, 2, 2}, red);
    Require(canvas.Restore(), "Ordinary save inside layer");
    Require(image.Pixels()[10] == 0 && canvas.Width() == 8, "Pending layer is isolated");
    Require(canvas.Restore() && !canvas.Restore(), "Layer restore and empty stack");
    Require(
        image.Pixels()[10] == 0x80800000 && image.Pixels()[11] == image.Pixels()[10] &&
            image.Pixels()[12] == image.Pixels()[10] && image.Pixels()[9] == 0 &&
            canvas.GetTransform().tx_ == 2,
        "Cropped layer composites overlap once and restores the root transform");

    /*
     * Parent clip and a fractional layer edge interpolate only once, even
     * when several foreground draws overlap at the edge.
     */
    canvas.SetTransform({});
    canvas.Clear();
    Path clip;
    clip.AddRectangle({1, 1}, 4, 4);
    canvas.Clip(clip);
    canvas.SaveLayer({1.5, 1, 2.5, 2});
    canvas.Clear(0xffff0000);
    Require(canvas.Restore(), "Restore fractional clipped layer");
    Require(
        image.Pixels()[9] == 0x80800000 && image.Pixels()[10] == 0xffff0000 &&
            image.Pixels()[12] == 0 && canvas.HasClip(),
        "Layer clip has correct single fractional coverage");
    canvas.ResetClip();

    const auto ramp = Gradient::Linear(
        {
            0, 0
    },
        {8, 0},
        std::array{ColorStop{0, 0xffff0000}, ColorStop{1, 0xff0000ff}});
    canvas.SaveLayer({2, 2, 4, 3});
    canvas.SaveLayer({3, 3, 2, 1});
    canvas.DrawRect({2, 2, 4, 3}, FillPaint(ramp));
    Require(canvas.Restore() && canvas.Restore(), "Nested cropped layers");
    Require(
        image.Pixels()[27] == ramp.Sample({3.5, 3.5}) &&
            image.Pixels()[28] == ramp.Sample({4.5, 3.5}) && image.Pixels()[26] == 0,
        "Nested layers preserve gradient sample positions");

    /*
     * A degenerate transformed boundary stays empty, including for Clear.
     */
    canvas.SetTransform({.xx_ = 0.5, .yx_ = 0.5, .xy_ = -0.5, .yy_ = 0.5});
    canvas.SaveLayer({0, 0, 0, 6});
    canvas.Clear(0xffffffff);
    Require(canvas.Restore() && image.Pixels()[0] == 0, "Degenerate layer stays empty");
}

/**
 * @brief Verifies that resetting the matrix respects saved state, device clips and layer origins.
 */
void TestResetTransform() {
    Image        image(12, 10);
    Canvas       canvas(image);
    const auto   ink = FillPaint(0xff234567);
    const Affine transform{.xx_ = 2, .yy_ = 3, .tx_ = 4, .ty_ = 1};
    canvas.SetTransform(transform);
    Path clip;
    clip.AddRectangle({0, 0}, 3, 2);
    canvas.Clip(clip);
    canvas.SaveLayer({0, 0, 3, 2});
    canvas.Save();
    canvas.Concat({.xx_ = 0, .yy_ = 0});
    canvas.ResetTransform();
    canvas.ResetTransform();
    Require(canvas.GetTransform().IsIdentity(), "Reset restores all matrix coefficients");
    canvas.DrawRect({3, 2, 2, 1}, ink);
    Require(canvas.Restore(), "Reset preserves saved state");
    const Point restored = canvas.GetTransform().Map({1, 1});
    Require(restored.x_ == 6 && restored.y_ == 4, "Reset only replaces the current saved matrix");
    canvas.DrawRect({1, 1, 1, 1}, ink);
    Require(canvas.Restore() && canvas.HasClip(), "Reset preserves the layer and device clip");
    canvas.ResetTransform();
    canvas.DrawRect({3, 6, 2, 1}, ink);
    for (int y = 0; y < image.Height(); ++y) {
        for (int x = 0; x < image.Width(); ++x) {
            const bool painted =
                (x == 4 && (y == 2 || y == 6)) || (x >= 6 && x < 8 && y >= 4 && y < 7);
            Require(
                image.Row(y)[x] == (painted ? 0xff234567u : 0u),
                "Reset draws in device coordinates inside the original clip and layer");
        }
    }
}

/**
 * @brief Compares bounded layers against independent full-image blur and color oracles.
 */
void TestLayerFilters() {
    Image  image(13, 5);
    Canvas canvas(image);
    auto   pixels = image.Pixels();
    canvas.DrawRect({0, 0, 3, 5}, FillPaint(0xffff0000));
    const GaussianBlur blur(1.0, 0.0, BlurQuality::EXACT);
    const auto         expected = blur.Apply(image);
    Paint              backdrop;
    backdrop.SetBackgroundBlur(&blur);
    canvas.SaveLayer({3, 1, 6, 3}, backdrop);
    canvas.DrawRect({6, 2, 1, 1}, FillPaint(0xff0000ff));
    Require(canvas.Restore(), "Restore backdrop blur");
    Require(
        pixels[13 + 3] == expected->Pixels()[13 + 3] && pixels[13 + 3] != 0 &&
            pixels[13 + 2] == 0xffff0000 && pixels[2 * 13 + 6] == 0xff0000ff && pixels[3] == 0,
        "Backdrop samples outside crop and leaves drawn content sharp");

    /*
     * The content blur sees only newly drawn pixels. Grayscale must preserve
     * alpha, including at image edges and after the NEON vector tail.
     */
    canvas.Clear();
    const auto grayscale = ColorFilter::Grayscale();
    Paint      overlay;
    overlay.SetContentBlur(&blur);
    overlay.SetLayerColorFilter(&grayscale);
    canvas.SaveLayer({2, 1, 9, 3}, overlay);
    canvas.DrawRect({6, 2, 1, 1}, FillPaint(0x80800000));
    Require(canvas.Restore(), "Restore filtered content");
    const unsigned center = pixels[2 * 13 + 6];
    const unsigned halo   = pixels[2 * 13 + 5];
    Require(
        center != 0 && halo != 0 && (center & 255) == ((center >> 8) & 255) &&
            (center & 255) == ((center >> 16) & 255) && pixels[2 * 13 + 1] == 0,
        "Content blur spreads alpha and grayscale evenly");

    Image colors(11, 1);
    for (std::size_t x = 0; x < colors.Pixels().size(); ++x) {
        const unsigned alpha = static_cast<unsigned>(x * 17);
        colors.Pixels()[x]   = (alpha << 24) | (alpha << 16);
    }
    grayscale.Apply(colors);
    for (std::size_t x = 0; x < colors.Pixels().size(); ++x) {
        const unsigned alpha = static_cast<unsigned>(x * 17);
        const unsigned gray  = (54 * alpha + 128) >> 8;
        Require(colors.Pixels()[x] == ((alpha << 24) | (gray * 0x010101)), "Grayscale vector tail");
    }
    ColorFilter::Invert().Apply(colors);
    Require(colors.Pixels()[0] == 0, "Color filters retain fully transparent alpha");
    const unsigned inverted = 17 - ((54 * 17 + 128) >> 8);
    Require(colors.Pixels()[1] == ((17u << 24) | (inverted * 0x010101)), "Inverted straight RGB");
}

#if defined(XOS_PICASSO_HAS_GLM)
/**
 * @brief Verifies GLM column order and rejects transforms requiring perspective division.
 */
void TestGlm() {
    const auto model = ToGlm({.tx_ = 4, .ty_ = 2}) * ToGlm({.xx_ = 2, .yy_ = 3});
    const auto map   = FromGlm(model);
    Require(map && map->Map({2, 1}).x_ == 8 && map->Map({2, 1}).y_ == 5, "GLM matrix composition");
    glm::mat4 matrix(1.0f);
    matrix[0][1]      = 2.0f;
    matrix[3][0]      = 7.0f;
    const auto planar = FromGlm(matrix);
    Require(
        planar && planar->Map({3, 0}).x_ == 10 && planar->Map({3, 0}).y_ == 6,
        "GLM 4x4 affine extract");
    matrix[0][3] = 0.5f;
    Require(!FromGlm(matrix), "Projective GLM mapping rejected");
}
#endif

/**
 * @brief Checks premultiplication, image transforms and in-place drawing.
 */
void TestImages() {
    /*
     * A row long enough for a vector batch and tail uses varying RGB and alpha.
     */
    std::array<std::uint8_t, 76>  rgba{};
    std::array<std::uint32_t, 19> expected{};
    for (std::size_t x = 0; x < expected.size(); ++x) {
        const unsigned r = (x * 17) % 256;
        const unsigned g = (x * 13) % 256;
        const unsigned b = (x * 23) % 256;
        const unsigned a = (x * 41) % 256;
        rgba[x * 4]      = static_cast<std::uint8_t>(r);
        rgba[x * 4 + 1]  = static_cast<std::uint8_t>(g);
        rgba[x * 4 + 2]  = static_cast<std::uint8_t>(b);
        rgba[x * 4 + 3]  = static_cast<std::uint8_t>(a);
        expected[x] = (a << 24) | (((r * a + 127) / 255) << 16) | (((g * a + 127) / 255) << 8) |
                      ((b * a + 127) / 255);
    }
    const auto imported = Image::FromRgba(19, 1, rgba);
    Require(std::ranges::equal(imported->Pixels(), expected), "Straight RGBA imports exactly");
    Image  destination(19, 1);
    Canvas canvas(destination);
    canvas.Clear(0xff7f4030);
    canvas.DrawImage(*imported);
    for (std::size_t x = 0; x < expected.size(); ++x) {
        Require(
            destination.Pixels()[x] == ReferenceBlend(0xff7f4030, expected[x]),
            "Varying source-over blit matches scalar rounding");
    }

    const std::array<std::uint8_t, 8> row{255, 0, 0, 255, 0, 0, 255, 255};
    const auto                        colors = Image::FromRgba(2, 1, row);
    canvas.Clear();
    canvas.SetTransform({.xx_ = 2.0});
    canvas.DrawImage(*colors);
    Require(
        destination.Pixels()[0] == 0xffff0000 && destination.Pixels()[1] == 0xffbf0040 &&
            destination.Pixels()[3] == 0xff0000ff,
        "Affine image drawing bilinearly samples pixels");
    canvas.SetTransform({});
    canvas.DrawImage(destination, {1.0, 0.0});
    Require(
        destination.Pixels()[2] == 0xffbf0040 && destination.Pixels()[4] == 0xff0000ff,
        "Self-drawing preserves the original source rows");

#if defined(XOS_PICASSO_HAS_IMAGE_LOAD)
    /*
     * Compact encoded PNG with one half-opaque red pixel and one opaque green pixel.
     */
    constexpr std::array<std::uint8_t, 74> png{
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44,
        0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0xf4,
        0x22, 0x7f, 0x8a, 0x00, 0x00, 0x00, 0x11, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8,
        0xcf, 0xc0, 0xd0, 0xc0, 0xf0, 0x9f, 0xe1, 0x3f, 0x00, 0x0e, 0x7d, 0x03, 0x7e, 0xea, 0xf6,
        0x93, 0xc0, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
    };
    const auto decoded = Image::Decode(png);
    const auto frozen  = ImageSnapshot::Decode(png);
    Require(
        std::ranges::equal(frozen.Raster().Pixels(), decoded->Pixels()),
        "Direct immutable PNG decode");
    Require(
        decoded->Width() == 2 && decoded->Height() == 1 && decoded->Pixels()[0] == 0x80800000 &&
            decoded->Pixels()[1] == 0xff00ff00,
        "Image decoder returns native premultiplied PNG pixels");
#if !defined(XOS_PICASSO_NO_EXCEPTIONS)
    bool rejected = false;
    try {
        static_cast<void>(Image::Decode(std::span(png).first(16)));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected, "Image decoder rejects truncation");
#endif
#endif
}

/**
 * @brief Checks exact and fast Gaussian kernels and composited shadows.
 */
void TestEffects() {
    Image  image(19, 17);
    Canvas canvas(image);
    canvas.DrawRect({9, 8, 1, 1}, FillPaint(0xffff0000));
    const GaussianBlur exact(1.0, BlurQuality::EXACT);
    const auto         filtered = exact.Apply(image);
    const auto         pixels   = filtered->Pixels();
    const std::size_t  center   = 8 * 19 + 9;
    Require(
        pixels[center] == 0x29290000 && pixels[center - 1] == pixels[center + 1] &&
            pixels[center - 19] == pixels[center + 19] && pixels[0] == 0,
        "Exact separable Gaussian kernel and transparent edge");
    exact.Apply(image, image);
    Require(
        std::ranges::equal(image.Pixels(), pixels),
        "Gaussian in-place result matches separate output");

    canvas.Clear(0x80604020);
    const auto constant = GaussianBlur(12.0, BlurQuality::FAST, BlurEdge::CLAMP).Apply(image);
    Require(
        std::ranges::all_of(constant->Pixels(), [](auto pixel) { return pixel == 0x80604020; }),
        "Fast box normalization preserves uniform premultiplied color at clamped edges");

    canvas.Clear();
    canvas.DrawRect({5, 8, 1, 1}, FillPaint(0xff0000ff));
    const auto shadow = DropShadow({7.0, 0.0}, 1.0, 0xc0000000).Apply(image);
    Require(
        shadow->Pixels()[8 * 19 + 5] == 0xff0000ff && shadow->Pixels()[8 * 19 + 12] == 0x1f000000,
        "Shadow uses translated filtered alpha");
}

/**
 * @brief Exercises captured source identity, immutable output lifetime and all blur cache keys.
 */
void TestSnapshotBlur() {
    Image source(29, 17);
    auto  retained   = source.Row(0);
    retained.front() = 0xff807040;
    const ImageSnapshot snapshot(source);
    retained.front() = 0xff406020;
    const ImageSnapshot edited(source, 0);
    Image               packed(29, 17);
    BlurWorkspace       workspace;
    for (const auto& filter :
         {GaussianBlur(0),
          GaussianBlur(2, 1, BlurQuality::EXACT),
          GaussianBlur(1, 2, BlurQuality::EXACT),
          GaussianBlur(1, 2, BlurQuality::EXACT, BlurEdge::CLAMP),
          GaussianBlur(1, 2, BlurQuality::FAST, BlurEdge::CLAMP)}) {
        const auto reference = filter.Apply(snapshot.Raster());
        filter.Apply(snapshot.Raster(), packed, workspace);
        Require(
            std::ranges::equal(reference->Pixels(), packed.Pixels()),
            "Workspace survives changing kernels");
        filter.Apply(snapshot, packed);
        Require(
            std::ranges::equal(reference->Pixels(), packed.Pixels()),
            "Snapshot blur preserves exact parameters");
        Require(
            std::ranges::equal(reference->Pixels(), filter.Apply(snapshot)->Pixels()),
            "Repeated blur yields identical pixels");
        filter.Apply(edited, packed);
        Require(
            std::ranges::equal(packed.Pixels(), filter.Apply(source)->Pixels()),
            "Uncached snapshot sees edited pixels");
    }
    workspace.Release();
    const GaussianBlur exact(4.0, BlurQuality::EXACT);
    exact.Apply(source, packed, workspace);
    Require(
        std::ranges::equal(exact.Apply(source)->Pixels(), packed.Pixels()),
        "Released workspace can be reused");
    const auto original = GaussianBlur(0).Apply(snapshot);
    Require(
        original->Pixels().front() == 0xff807040 && edited.Raster().Pixels().front() == 0xff406020,
        "Source edits through retained pointers preserve snapshot identity");
    const auto surviving = GaussianBlur(0).Apply(ImageSnapshot(source));
    Require(
        surviving->Pixels().front() == retained.front(),
        "Filtered output outlives temporary inputs");
}

/**
 * @brief Compares sampled spans against individual samples, including hard stops and extensions.
 */
void TestGradientSpans() {
    const std::array stops{
        ColorStop{ 0.0, 0x80402010u},
        ColorStop{0.25, 0xffa06040u},
        ColorStop{0.25, 0x60204030u},
        ColorStop{ 1.0, 0xff123456u}
    };
    Image  image(335, 211);
    Canvas canvas(image);
    Paint  paint;
    paint.SetOperator(BlendOperator::SOURCE);

    /*
     * This extent exercises the exact color table. Axis-aligned, diagonal,
     * radial and conic spans must all agree with independent point queries.
     */
    /**
     * @brief Checks span output at each pixel against independent point sampling.
     * @param gradient Gradient and extension behavior under test.
     */
    const auto verify = [&](const Gradient& gradient) {
        paint.SetGradient(gradient);
        canvas.DrawRect({0, 0, 335, 211}, paint);
        for (int y = 0; y < 211; ++y) {
            for (int x = 0; x < 335; ++x) {
                Require(
                    image.Pixels()[static_cast<std::size_t>(y * 335 + x)] ==
                        gradient.Sample({x + 0.5, y + 0.5}),
                    "Gradient scanlines preserve individual sample colors");
            }
        }
    };
    for (const auto extend :
         {GradientExtend::NONE,
          GradientExtend::PAD,
          GradientExtend::REPEAT,
          GradientExtend::REFLECT}) {
        verify(Gradient::Linear({80.5, 0}, {232.5, 0}, stops, extend));
        verify(Gradient::Linear({0, 20.5}, {0, 114.5}, stops, extend));
        verify(Gradient::Linear({12.75, 67.5}, {264.0, 186.5}, stops, extend));
        verify(Gradient::Radial({90.5, 90.5}, 0, {100.5, 110.5}, 160, stops, extend));
    }
    verify(Gradient::Conic({180.5, 105.5}, -0.25, stops));
    for (const Point center : {
             Point{         180,          105},
             Point{       180.5,        105.5},
             Point{      -23.25,       34.375},
             Point{      370.25,        201.5},
             Point{83.5 + 1e-13, 74.5 - 1e-13}
    }) {
        verify(Gradient::Radial(center, 0, center, 120, stops));
        verify(Gradient::Conic(center, std::numbers::pi - 1e-14, stops));
    }
    verify(Gradient::Linear({-7, 5}, {153, -85}, stops));
    verify(Gradient::Linear({153, -85}, {-7, 5}, stops));
    verify(Gradient::Linear({6, 7}, {6.00000000001, 12}, stops));
    const std::array closeStops{
        ColorStop{0, 0xff000000},
        ColorStop{0, 0xff102030},
        ColorStop{0.5, 0xff303030},
        ColorStop{std::nextafter(0.5, 1.0), 0xffffffff},
        ColorStop{1, 0xff208040},
        ColorStop{1, 0xff020202}
    };
    verify(Gradient::Linear({260.5, 0.5}, {54.5, 206.5}, closeStops));
    verify(Gradient::Radial({167.5, 105.5}, 0, {167.5, 105.5}, 120, closeStops));
    verify(Gradient::Conic({167.5, 105.5}, std::numbers::pi / 4, closeStops));
    std::array<ColorStop, 12> dense;
    for (unsigned i = 0; i < dense.size(); ++i) {
        dense[i] = {i / 11.0, i % 2 ? 0xffffffffu : 0xff000000u};
    }
    verify(Gradient::Conic({130, 70}, -1.25, dense));
}

/**
 * @brief Verifies coverage cache hits preserve paint, edge mode and changed geometry.
 */
void TestCoverageReuse() {
    Image  result(64, 48);
    Image  expected(64, 48);
    Canvas canvas(result);
    Path   curve;
    curve.MoveTo({2.5, 6.25});
    curve.CubicTo({32.5, -1.25}, {58.25, 65.5}, {11.25, 41.5});
    curve.Close();
    Paint paint;
    /**
     * @brief Draws the same path with cached and newly constructed canvases.
     */
    const auto compare = [&] {
        canvas.Clear(0xff191923);
        canvas.Draw(curve, paint);
        Canvas reference(expected);
        reference.Clear(0xff191923);
        reference.Draw(curve, paint);
        Require(
            std::ranges::equal(result.Pixels(), expected.Pixels()),
            "Replayed path coverage matches fresh scan conversion");
    };
    for (bool antialias : {true, false, true}) {
        paint.SetAntialias(antialias);
        for (std::uint32_t color : {0x80204060u, 0xff112233u, 0x50104020u}) {
            paint.SetColor(color);
            compare();
        }
    }
    curve.AddRectangle({16.5, 4.5}, 20, 10);
    paint.SetFillRule(FillRule::EVEN_ODD);
    compare();
    compare();
}

/**
 * @brief Checks scanline prefix changes on block boundaries against exact rectangular areas.
 */
void TestSparseCoverageColumns() {
    constexpr std::array strips{
        Rect{     0,  4.0,  63.25, 0.25},
        Rect{    63, 4.25, 129.75, 0.25},
        Rect{    64,  4.5,    129, 0.25},
        Rect{ 127.5, 4.75,   64.5, 0.25},
        Rect{192.25,    7,   0.75,    1}
    };
    Path path;
    for (const auto rect : strips) {
        path.AddRectangle({rect.x_, rect.y_}, rect.width_, rect.height_);
    }
    Image image(193, 10);
    Canvas(image).Draw(path, FillPaint(0xffffffff));
    for (int y = 0; y < image.Height(); ++y) {
        for (int x = 0; x < image.Width(); ++x) {
            double area = 0;
            for (const auto rect : strips) {
                const double width =
                    std::min(x + 1.0, rect.x_ + rect.width_) - std::max(double(x), rect.x_);
                const double height =
                    std::min(y + 1.0, rect.y_ + rect.height_) - std::max(double(y), rect.y_);
                area += std::max(0.0, width) * std::max(0.0, height);
            }
            Require(
                (image.Row(y)[x] >> 24) == static_cast<unsigned>(area * 255.0 + 0.5),
                "Disjoint subpixel strips retain exact coverage across word boundaries");
        }
    }
}

/**
 * @brief Compares moving miter outlines and binary dash endpoints with independent device strips.
 */
void TestMovingStrokeCoverage() {
    Path curve;
    curve.MoveTo({20.25, 10.5});
    curve.CubicTo({340.5, 4}, {550, 355}, {150.5, 325.25});
    curve.CubicTo({2, 200}, {25.5, 90.5}, {20.25, 10.5});
    curve.Close();

    Path corners;
    corners.MoveTo({71.5, 40.5});
    corners.LineTo({53.25, 110.75});
    corners.LineTo({162, 142.25});
    corners.LineTo({161.5, -5.25});

    const std::array dashes{7.25, 3.0, 2.75};
    Image            actual(600, 368);
    Image            expected(600, 368);
    Canvas           canvas(actual);
    for (const auto* path : {&curve, &corners}) {
        StrokeStyle style;
        style.width_ = path == &curve ? 2.5 : 1.5;
        style.cap_   = path == &curve ? LineCap::BUTT : LineCap::SQUARE;
        style.join_  = path == &curve ? LineJoin::MITER : LineJoin::BEVEL;
        for (bool dashed : {false, true}) {
            if (dashed) {
                style.dashes_      = dashes;
                style.dash_offset_ = 2.2;
            }
            const auto strips = StrokeOutline(*path, style);
            for (bool smooth : {true, false, true}) {
                auto ink = StrokePaint(0x80563412, style);
                ink.SetAntialias(smooth);
                auto fill = ink;
                fill.SetStyle(PaintStyle::FILL);
                for (const Point offset : {
                         Point{-3, 3},
                         Point{ 1, 2},
                         Point{ 5, 1},
                         Point{11, 0}
                }) {
                    canvas.Clear(0xff1a2938);
                    canvas.Draw(*path, offset, ink);
                    Canvas direct(expected);
                    direct.Clear(0xff1a2938);
                    direct.Draw(TransformPath(strips, {.tx_ = offset.x_, .ty_ = offset.y_}), fill);
                    Require(
                        std::ranges::equal(actual.Pixels(), expected.Pixels()),
                        "Translated cached strokes match explicitly placed segment strips");
                }
            }
        }
    }
}

/**
 * @brief Verifies dash visibility and corner coverage close to subpixel phase transitions.
 */
void TestDashPhaseAtCubicJoins() {
    Image                image(1280, 720);
    Canvas               canvas(image);
    constexpr std::array longDash{12.0, 6.0}, shortDash{2.0, 2.0};
    StrokeStyle          style{.width_ = 4.0, .miter_limit_ = 4.0};
    for (bool dense : {false, true}) {
        style.dashes_  = dense ? std::span(shortDash) : std::span(longDash);
        const auto ink = StrokePaint(0xffffffff, style);
        for (int frame : {44, 134, 219}) {
            Path path;
            path.MoveTo({80.25, 40.5});
            path.CubicTo({680.5 + frame * 0.25, 25}, {1100, 710}, {300.5, 650.25});
            path.CubicTo({5, 400}, {50.5, 180.5}, {80.25, 40.5});
            path.Close();
            canvas.Clear();
            canvas.Draw(path, ink);

            /**
             * @brief Compares analytic coverage at a join against an independent subpixel sampler.
             * @param x Pixel column at the seam or shared cubic endpoint.
             * @param y Pixel row at the selected join.
             * @param reference Independent eight-bit coverage.
             */
            const auto check = [&](int x, int y, int reference) {
                const int alpha = static_cast<int>(image.Row(y)[x] >> 24);
                Require(
                    std::abs(alpha - reference) <= 20,
                    "Dash transition keeps the shared corner face");
            };
            if (frame == 44) {
                check(78, 38, 51);
                check(79, 39, 255);
                check(79, 40, 255);
            } else if (frame == 134) {
                check(300, 650, 76);
                check(299, 651, 98);
                check(300, 651, 0);
            } else {
                check(300, 650, dense ? 129 : 132);
                check(299, 651, dense ? 231 : 0);
                check(300, 651, dense ? 106 : 149);
            }
        }
    }
}

/**
 * @brief Checks that zero-length square dashes follow the tangent of a slanted line.
 */
void TestSquareDashDots() {
    Path line;
    line.MoveTo({12, 12});
    line.LineTo({27, 32});
    constexpr std::array dots{0.0, 15.0};
    StrokeStyle          style{.width_ = 10.0, .cap_ = LineCap::SQUARE, .dashes_ = dots};
    Image                actual(40, 42), expected(40, 42);
    Canvas(actual).Draw(line, StrokePaint(0xffffffff, style));

    /*
     * The 3:4 tangent displaces the leading and trailing faces by (3,4)
     * and the two sides by (-4,3). The 25-unit line contains two dash dots.
     */
    Path squares;
    for (Point center : {
             Point{12, 12},
             Point{21, 24}
    }) {
        const std::array corners{
            Point{center.x_ + 1, center.y_ - 7},
            Point{center.x_ + 7, center.y_ + 1},
            Point{center.x_ - 1, center.y_ + 7},
            Point{center.x_ - 7, center.y_ - 1}
        };
        squares.AddPolygon(corners);
    }
    Canvas(expected).Draw(squares, FillPaint(0xffffffff));
    Require(
        std::ranges::equal(actual.Pixels(), expected.Pixels()),
        "Square dash dots retain the segment tangent");
}

/**
 * @brief Checks the dense-dash rasterizer against the global winding sweep on the same geometry.
 */
void TestDashGroupCoverage() {
    Image actual(180, 128);
    Image expected(180, 128);

    /**
     * @brief Draws the compact outline and its general-sweep equivalent.
     * @param outline Winding pieces in device coordinates.
     * @param rule Interior predicate used on both canvases.
     */
    const auto compare = [&](const Path& outline, FillRule rule) {
        /*
         * An open, edgeless subpath selects the general winding sweep and
         * contributes no coverage. A translucent draw exposes double blending.
         */
        auto fullSweep = outline;
        fullSweep.MoveTo({0.25, 0.75});
        const auto ink = FillPaint(0x90613821, rule);
        Canvas     local(actual);
        Canvas     general(expected);
        local.Clear(0xff174355);
        general.Clear(0xff174355);
        local.Draw(outline, ink);
        general.Draw(fullSweep, ink);
        Require(
            std::ranges::equal(actual.Pixels(), expected.Pixels()),
            "Compact contour coverage matches the global sweep in every pixel");
    };

    Path curve;
    curve.MoveTo({-7.25, 12.5});
    curve.CubicTo({96.3, 4}, {185, 120}, {39.5, 103.25});
    curve.CubicTo({-4, 70}, {10.5, 31.5}, {-7.25, 12.5});
    curve.Close();
    constexpr std::array shortDash{2.0, 2.0};
    constexpr std::array oddDash{0.0, 2.0, 3.75};
    StrokeStyle          style;
    style.width_ = 3.75;
    for (const auto cap : {LineCap::BUTT, LineCap::SQUARE, LineCap::ROUND}) {
        style.cap_ = cap;
        for (auto pattern :
             {std::span<const double>(shortDash), std::span<const double>(oddDash)}) {
            style.dashes_ = pattern;
            for (double phase : {-1.5, 0.0, 2.25}) {
                style.dash_offset_ = phase;
                compare(Detail::BuildStrokeOutline(curve, style, 0.1, true), FillRule::WINDING);
            }
        }
    }

    /*
     * Include shared pixels, reversed coincident contours, a self-intersection,
     * a degenerate contour and coverage on both sides of a half-byte tie.
     */
    Path pieces;
    pieces.MoveTo({2.125, 2.125});
    pieces.Close();
    for (int i = 0; i < 36; ++i) {
        const double     x = (i % 9) * 18 + 0.5, y = (i / 9) * 20 + 0.25;
        const std::array outline{
            Point{      x,       y},
            Point{  x + 7, y + 0.5},
            Point{x + 7.5,   y + 4},
            Point{x - 0.5,   y + 4}
        };
        pieces.AddPolygon(outline);
        if (i % 6 == 0) {
            const std::array reverse{outline[3], outline[2], outline[1], outline[0]};
            pieces.AddPolygon(reverse);
        } else if (i % 6 == 1) {
            pieces.AddRectangle({x + 0.25, y + 0.125}, 3.5, 3.25);
        } else if (i % 6 == 2) {
            const std::array crossing{outline[1], outline[3], outline[0], outline[2]};
            pieces.AddPolygon(crossing);
        } else if (i % 6 == 3) {
            pieces.AddRectangle({x + 8, y}, 0.5 + 1e-11, 2);
        }
    }

    /*
     * The second placement moves the same crossings away from rounding ties,
     * exercising local group winding on both sides of the fallback boundary.
     */
    const auto skewed =
        TransformPath(pieces, {.yx_ = 0.017, .xy_ = 0.031, .tx_ = 0.189, .ty_ = -0.217});
    for (const auto rule : {FillRule::WINDING, FillRule::EVEN_ODD}) {
        compare(pieces, rule);
        compare(skewed, rule);
    }
}

/**
 * @brief Compares direct and accelerated Gaussian rounding for sampled nonuniform pixels.
 */
void TestGaussianRounding() {
    Image input(41, 2);
    Image output(41, 2);
    /*
     * Unlike a uniform or impulse input, the varying channels create results
     * arbitrarily close to half-integer rounding boundaries.
     */
    for (std::size_t i = 0; i < input.Pixels().size(); ++i) {
        const auto alpha  = static_cast<unsigned>((41 * i + 16) % 256);
        input.Pixels()[i] = (alpha << 24) | ((alpha / 2) << 16) | ((alpha / 3) << 8) | (alpha / 7);
    }
    for (const double sigma : {0.1, 0.7, 1.0, 2.0, 4.25, 16.0, 64.0}) {
        const int           radius = static_cast<int>(std::ceil(3 * sigma));
        std::vector<double> weights(2 * radius + 1);
        double              total = 0.0;
        for (int tap = -radius; tap <= radius; ++tap) {
            const double distance = tap / sigma;
            weights[tap + radius] = std::exp(-0.5 * distance * distance);
            total += weights[tap + radius];
        }
        for (double& weight : weights) {
            weight /= total;
        }
        for (const auto edge : {BlurEdge::CLAMP, BlurEdge::TRANSPARENT}) {
            GaussianBlur(sigma, 0.0, BlurQuality::EXACT, edge).Apply(input, output);
            for (int y = 0; y < 2; ++y) {
                for (int x = 0; x < 41; ++x) {
                    std::uint32_t expected = 0;
                    for (unsigned shift = 0; shift < 32; shift += 8) {
                        double sum = 0.0;
                        for (int tap = -radius; tap <= radius; ++tap) {
                            const int n = x + tap;
                            if (edge == BlurEdge::CLAMP || (n >= 0 && n < 41)) {
                                const auto index =
                                    static_cast<std::size_t>(y * 41 + std::clamp(n, 0, 40));
                                const auto channel = (input.Pixels()[index] >> shift) & 255;
                                sum += channel * weights[tap + radius];
                            }
                        }
                        expected |= static_cast<std::uint32_t>(sum + 0.5) << shift;
                    }
                    Require(
                        output.Pixels()[static_cast<std::size_t>(y * 41 + x)] == expected,
                        "Fixed-point blur produces double-precision channel rounding");
                }
            }
        }
    }

    /*
     * A separate output must receive the same vector blocks and tail as an
     * in-place draw, without modifying the input.
     */
    Image source(17, 1);
    Image destination(17, 1);
    Canvas(source).Clear(0x80602010);
    ColorFilter::Grayscale().Apply(source, destination);
    const unsigned value = (54 * 96 + 183 * 32 + 19 * 16 + 128) >> 8;
    Require(
        std::ranges::all_of(
            destination.Pixels(),
            [value](auto pixel) { return pixel == (0x80000000u | (value * 0x010101)); }) &&
            source.Pixels().back() == 0x80602010,
        "Out-of-place grayscale preserves source pixels");
}

/**
 * @brief Checks nested half-open integer clipping for solid and image operations.
 */
void TestIntegerClipFastPath() {
    constexpr auto kBackground = 0xff102030u;
    Image          output(15, 13);
    Image          full(15, 13);
    Image          source(8, 7);
    Canvas(source).Clear(0x80502010);
    Canvas canvas(output);
    Canvas reference(full);
    canvas.Clear(kBackground);
    reference.Clear(kBackground);

    Path outer;
    outer.AddRectangle({2, 1}, 10, 9);
    canvas.Clip(outer);
    canvas.Save();
    canvas.SetTransform({.tx_ = 1, .ty_ = 2});
    Path inner;
    inner.AddRectangle({2, 0}, 9, 8);
    canvas.Clip(inner);
    canvas.SetTransform({});

    /**
     * @brief Draws a comparable mixture of native blits and fractional rectangles.
     * @param target Canvas receiving the test draw sequence.
     */
    const auto draw = [&](Canvas& target) {
        target.DrawRect(-4, 0, 19, 7, FillPaint(0xff617425));
        target.DrawRect({0.125, 2.25, 12.375, 8.5}, FillPaint(0x80302070));
        target.DrawImage(source, {5, 5});
        target.DrawImage(source, {-3, -2});
    };
    draw(canvas);
    draw(reference);
    for (int y = 0; y < output.Height(); ++y) {
        for (int x = 0; x < output.Width(); ++x) {
            const auto index  = static_cast<std::size_t>(y * output.Width() + x);
            const bool inside = x >= 3 && x < 12 && y >= 2 && y < 10;
            Require(
                output.Pixels()[index] == (inside ? full.Pixels()[index] : kBackground),
                "Integer clip preserves unmodified coverage inside its pixel bounds");
        }
    }
    Require(canvas.Restore() && canvas.HasClip(), "Outer integer clip restored");
    canvas.DrawRect(2, 1, 1, 1, FillPaint(0xffaabbcc));
    Require(
        output.Pixels()[17] == 0xffaabbcc,
        "Outer clip accepts pixels outside the former inner clip");
    canvas.Clip(Path{});
    canvas.DrawRect(2, 1, 1, 1, FillPaint(0xffffffff));
    Require(output.Pixels()[17] == 0xffaabbcc, "Empty pixel clip rejects all draws");
}

/**
 * @brief Confirms integer placement and cached strokes preserve the current paint.
 */
void TestPathPlacement() {
    Image  cached(96, 86);
    Image  direct(96, 86);
    Canvas canvas(cached);

    Path shape;
    shape.MoveTo({-5.25, 4.5});
    shape.CubicTo({16.5, -7.25}, {42.5, 35.25}, {22.25, 46.5});
    shape.CubicTo({10.5, 53.75}, {-22.25, 22.5}, {-5.25, 4.5});
    shape.Close();
    Path clip;
    clip.AddRectangle({3, 4}, 84, 74);
    canvas.Clip(clip);

    Paint paint = FillPaint(0x80306024);
    paint.SetOpacity(198);
    StrokeStyle line;
    line.cap_  = LineCap::ROUND;
    line.join_ = LineJoin::ROUND;
    const std::array dashes{5.5, 4.25, 3.75};
    line.dashes_ = dashes;
    for (auto style : {PaintStyle::FILL, PaintStyle::STROKE, PaintStyle::FILL_AND_STROKE}) {
        paint.SetStyle(style);
        for (int phase = 0; phase < 4; ++phase) {
            line.width_       = phase < 2 ? 2.5 : 3.25;
            line.dash_offset_ = phase < 2 ? 0.5 : -1.25;
            paint.SetStrokeStyle(line);
            paint.SetColor(phase == 3 ? 0x80306024u : 0xc0406080u);
            const Point offset{12.0 + 6 * phase, 7.0 + 5 * phase};
            canvas.Clear(0xff293030);
            canvas.Draw(shape, offset, paint);

            Canvas reference(direct);
            reference.Clear(0xff293030);
            reference.Clip(clip);
            Path expanded;
            if (style != PaintStyle::FILL) {
                expanded = StrokeOutline(shape, line);
                if (style == PaintStyle::FILL_AND_STROKE) {
                    expanded = CombinePaths(shape, expanded, PathOperation::UNION);
                }
            }
            const Path& geometry    = style == PaintStyle::FILL ? shape : expanded;
            const auto  transformed = TransformPath(geometry, {.tx_ = offset.x_, .ty_ = offset.y_});
            auto        flatPaint   = paint;
            flatPaint.SetStyle(PaintStyle::FILL);
            reference.Draw(transformed, flatPaint);
            Require(
                std::ranges::equal(cached.Pixels(), direct.Pixels()),
                "Path placement and tiles match fresh device-space scan conversion");
            Require(
                canvas.GetTransform().IsIdentity() && canvas.HasClip(),
                "Per-draw placement preserves transform and clip state");
        }
    }
}

/**
 * @brief Checks changing boolean operands, independent winding rules, and retained curve tolerance.
 */
void TestIntersectionReuse() {
    Path a, b;
    a.MoveTo({4, 2});
    a.CubicTo({26, 13}, {7, 33}, {10, 34});
    a.CubicTo({-10, 26}, {6, 12}, {4, 2});
    a.Close();
    for (unsigned phase = 0; phase < 8; ++phase) {
        b.Clear();
        b.MoveTo({double(phase), 1});
        b.LineTo({21, 12});
        b.LineTo({17, 12});
        b.LineTo({6, 31});
        b.LineTo({18, 18});
        b.LineTo({2, 10});
        b.Close();
        if (phase % 2) {
            b.AddRectangle({4, 12}, 4, 4);
        }
        for (double tolerance : {0.125, 0.125, 0.125, 0.01}) {
            const auto result = a.Combine(
                b, PathOperation::INTERSECTION, FillRule::WINDING, FillRule::EVEN_ODD, tolerance);
            const auto outline = ProbeOutline(result);
            const auto source  = ProbeOutline(a);
            const auto other   = ProbeOutline(b);
            for (int y = 1; y < 34; y += 2) {
                for (int x = 0; x < 23; x += 2) {
                    const Point p{x + 0.371, y + 0.693};
                    Require(
                        outline(p) ==
                            (source(p, FillRule::WINDING) && other(p, FillRule::EVEN_ODD)),
                        "Intersection preserves both interiors");
                }
            }
        }
    }
    const Path copy = a;
    a.Clear();
    a.AddRectangle({100, 100}, 1, 1);
    Require(
        a.Combine(b, PathOperation::INTERSECTION).Commands().empty(),
        "Mutation invalidates retained subdivisions");
    a = copy;
    Require(
        !a.Combine(b, PathOperation::INTERSECTION).Commands().empty(),
        "Copy assignment replaces prepared geometry");
}

/**
 * @brief Check every overlap, containment, contact and separation of small integer boxes.
 */
void TestRectangleArrangements() {
    constexpr std::array operations{
        PathOperation::UNION,
        PathOperation::INTERSECTION,
        PathOperation::DIFFERENCE,
        PathOperation::XOR,
        PathOperation::REVERSE_DIFFERENCE};
    Path outer;
    outer.AddRectangle({1, 1}, 3, 3);
    for (int x0 = 0; x0 < 5; ++x0) {
        for (int x1 = x0 + 1; x1 <= 5; ++x1) {
            for (int y0 = 0; y0 < 5; ++y0) {
                for (int y1 = y0 + 1; y1 <= 5; ++y1) {
                    Path other;
                    other.AddRectangle({double(x1), double(y0)}, x0 - x1, y1 - y0);
                    for (size_t k = 0; k < operations.size(); ++k) {
                        const auto result = TryCombinePaths(outer, other, operations[k]);
                        Require(
                            result && result->ResolveFillRule() == FillRule::EVEN_ODD,
                            "Rectangle operation and default fill");
                        for (int y = 0; y < 5; ++y) {
                            for (int x = 0; x < 5; ++x) {
                                const bool       a = x >= 1 && x < 4 && y >= 1 && y < 4;
                                const bool       b = x >= x0 && x < x1 && y >= y0 && y < y1;
                                const std::array truth{a || b, a && b, a && !b, a != b, b && !a};
                                Require(
                                    result->Contains({x + 0.5, y + 0.5}) == truth[k],
                                    "Rectangle set truth table");
                            }
                        }
                    }
                }
            }
        }
    }
}

/**
 * @brief Check the shared convexity proof, inherited fill and failed-operation contract.
 */
void TestContourContracts() {
    std::array<Point, 5> star{
        {{0, -5}, {3, 4}, {-5, -2}, {5, -2}, {-3, 4}}
    };
    Require(Detail::ConvexTurn(star, true) == 0, "A star turns twice and cannot use a fan");
    std::array<Point, 5> flat{
        {{0, 0}, {2, 0}, {4, 0}, {4, 4}, {0, 4}}
    };
    Require(
        Detail::ConvexTurn(flat, false) > 0 && Detail::ConvexTurn(flat, true) == 0,
        "Only the clipping proof admits collinear vertices");
    std::ranges::reverse(flat);
    Require(Detail::ConvexTurn(flat, false) < 0, "Reversing a convex outline changes orientation");

    Path a, b;
    a.AddRectangle({0, 0}, 10, 10);
    b.AddRectangle({2, 2}, 5, 5);
    const auto ring    = a.Combine(b, PathOperation::DIFFERENCE);
    Path       copy    = ring;
    auto       shifted = TransformPath(copy, {.tx_ = 1, .ty_ = 1});
    Require(!shifted.Contains({4, 4}) && shifted.Contains({1.5, 1.5}), "Transform retains holes");
    auto clipped = copy.Combine(b, PathOperation::INTERSECTION);
    Require(!clipped.Contains({3, 3}), "Chained operations inherit both fills");
    copy.Clear();
    Require(copy.ResolveFillRule() == FillRule::WINDING, "Clear restores default fill");
    Image  pixels(10, 10);
    Canvas canvas(pixels);
    canvas.Clip(ring);
    canvas.DrawRect({0, 0, 10, 10}, FillPaint(0xffffffff));
    Require(pixels.Row(1)[1] == 0xffffffff && pixels.Row(3)[3] == 0, "Clip preserves a hole");

    Path large;
    for (int i = 0; i < 1030; ++i) {
        large.MoveTo({0, 0});
        large.CubicTo({2, 3}, {4, 5}, {6, 2});
        large.Close();
    }
    Require(
        CombinePaths(Path{}, large, PathOperation::DIFFERENCE).Commands().empty() &&
            CombinePaths(large, Path{}, PathOperation::INTERSECTION).Commands().empty(),
        "Empty annihilators do not need the other operand's graph");
    Require(
        !TryCombinePaths(large, b, PathOperation::UNION),
        "Unresolved curves cannot become polygons");
    Require(
        TryCombinePaths(a, a, PathOperation::DIFFERENCE)->Commands().empty(),
        "A successful empty result differs from unresolved topology");
}

/**
 * @brief Verify that reusing a result never aliases path storage or hides input mutations.
 */
void TestBooleanResultOwnership() {
    /*
     * Two nested contours run in the same direction. Their center distinguishes
     * winding from parity without relying on samples at an antialiased edge.
     */
    Path rings;
    rings.AddRectangle({0, 0}, 32, 32);
    rings.AddRectangle({8, 8}, 16, 16);
    Path probe;
    probe.AddRectangle({12, 12}, 8, 8);
    const Point center{16, 16};

    /*
     * Repeat past admission and discard the returned storage each time. A later
     * hit must still reconstruct all commands with the original output rule.
     */
    for (int pass = 0; pass < 5; ++pass) {
        auto result = TryCombinePaths(rings, probe, PathOperation::INTERSECTION);
        Require(result && result->Contains(center), "Winding includes the inner ring");
        Require(result->ResolveFillRule() == FillRule::EVEN_ODD, "Result retains output parity");
        result->Clear();
    }
    rings.SetFillRule(FillRule::EVEN_ODD);
    Require(
        CombinePaths(rings, probe, PathOperation::INTERSECTION).Commands().empty(),
        "Changing the preferred rule invalidates the cached classification");
    Require(
        CombinePaths(rings, probe, PathOperation::UNION).Contains(center),
        "Changing the predicate selects a different face");
    Require(
        CombinePaths(rings, probe, PathOperation::INTERSECTION, FillRule::WINDING).Contains(center),
        "Explicit rule takes precedence over the path preference");

    /*
     * Rebuild at the same address with the same command count. Only the
     * interior control changes, moving the arch across the probe point.
     */
    Path arch;
    for (double height : {0.0, 40.0, 0.0}) {
        arch.Clear();
        arch.MoveTo({0, 24});
        arch.QuadraticTo({16, height}, {32, 24});
        arch.Close();
        for (int pass = 0; pass < 4; ++pass) {
            const auto cut = TryCombinePaths(arch, probe, PathOperation::INTERSECTION);
            Require(
                cut && cut->Contains(center) == (height == 0),
                "Quadratic control changes invalidate previous hits");
        }
    }
}

/**
 * @brief Exercise repeated masks against a fresh CPU canvas through paint and geometry changes.
 */
void TestRepeatedBooleanCoverage() {
    Path loop, box;
    loop.MoveTo({5, 30});
    loop.CubicTo({58, -10}, {58, 70}, {5, 30});
    loop.Close();
    box.AddRectangle({20.25, 15.5}, 26.5, 31);
    Image  image(64, 64), control(64, 64);
    Canvas cached(image);
    for (auto operation :
         {PathOperation::UNION,
          PathOperation::XOR,
          PathOperation::DIFFERENCE,
          PathOperation::INTERSECTION,
          PathOperation::REVERSE_DIFFERENCE}) {
        const auto mask   = CombinePaths(loop, box, operation);
        const auto replay = CombinePaths(loop, box, operation);
        Require(std::ranges::equal(mask.Commands(), replay.Commands()), "Stable junction tracing");
        for (bool aa : {true, false}) {
            for (int frame = 0; frame < 12; ++frame) {
                Paint paint;
                paint.SetAntialias(aa);
                paint.SetColor(frame < 5 ? 0xffc7512a : 0xff2c89df);
                if (frame >= 9) {
                    paint.SetFillRule(FillRule::WINDING);
                }
                Canvas     direct(control);
                const auto background = frame % 2 ? 0x80441061u : 0xff1872aeu;
                cached.Clear(background);
                direct.Clear(background);
                cached.Draw(mask, paint);
                direct.Draw(mask, paint);
                Require(
                    std::ranges::equal(image.Pixels(), control.Pixels()),
                    "Warm and cold boolean coverage must agree byte for byte");
            }
        }
    }
}

/**
 * @brief Compare displaced coverage against fresh draws as geometry and paint change.
 * @throws std::runtime_error If any pixel differs from the first-use renderer.
 */
void TestCoverageHistory() {
    /*
     * Keep one canvas alive while its paths are repeatedly destroyed and rebuilt.
     * The smaller batch permits reuse. The larger batch forces set replacement.
     */
    Image  image(73, 67), reference(73, 67);
    Canvas cached(image);
    Path   clip;
    clip.AddRectangle({7, 9}, 53, 47);
    for (int count : {43, 683, 43}) {
        for (int frame = 0; frame < 13; ++frame) {
            /*
             * Vary the source and background independently of the mask. Switch
             * between unordered opaque replay and ordered translucent compositing.
             */
            Paint paint;
            paint.SetColor(frame % 2 ? 0xff1c3087 : 0xffc76419);
            paint.SetOpacity(frame == 3 || frame == 4 ? 133 : 255);
            paint.SetAntialias(frame < 8 || frame == 12);
            paint.SetFillRule(frame < 5 ? FillRule::EVEN_ODD : FillRule::WINDING);
            paint.SetTolerance(frame < 6 ? 0.25 : 0.125);
            const bool clipped = frame >= 7 && frame < 11;
            if (clipped) {
                cached.Clip(clip);
            }
            for (int index = 0; index < count; ++index) {
                /*
                 * Change only a control coordinate, leaving endpoints and the
                 * inner rectangle fixed so endpoint-only comparisons would fail.
                 */
                Path path;
                path.MoveTo({2.25, 32});
                path.CubicTo({6, -11 + index / 32.0}, {65, 3}, {68.5, 34});
                path.QuadraticTo({37, 83}, {2.25, 32});
                path.Close();
                path.AddRectangle({21.25, 19.5}, 18.75, 19);

                /*
                 * The fresh canvas cannot reuse any previously painted mask.
                 * Check the entire target, including pixels outside the clip.
                 */
                Canvas cold(reference);
                if (clipped) {
                    cold.Clip(clip);
                }
                const auto background = index % 2 ? 0x80311522u : 0xff1c3087u;
                cached.Clear(background);
                cold.Clear(background);
                cached.Draw(path, paint);
                cold.Draw(path, paint);
                Require(
                    std::ranges::equal(image.Pixels(), reference.Pixels()),
                    "Displaced coverage must match an independent cold draw");
            }
            cached.ResetClip();
        }
    }
}

/**
 * @brief Verify a loop remains curved and an inflection split preserves its two filled lobes.
 */
void TestCurveBranches() {
    Path bent;
    bent.MoveTo({2, 20});
    bent.CubicTo({10, -10}, {30, 50}, {38, 20});
    bent.Close();
    Path outer;
    outer.AddRectangle({-5, -15}, 55, 75);
    const auto merged = CombinePaths(bent, Path{}, PathOperation::UNION);
    Require(
        std::ranges::count_if(
            merged.Commands(),
            [](const PathCommand& command) { return command.verb_ == PathVerb::CUBIC; }) >= 2,
        "Inflection retains both cubic branches");
    Require(
        merged.Contains({10, 16}) && merged.Contains({30, 24}) && !merged.Contains({10, 24}) &&
            !merged.Contains({30, 16}),
        "Crossing the closing chord preserves both lobes");
    const auto inverted = CombinePaths(outer, bent, PathOperation::DIFFERENCE);
    Require(
        !inverted.Contains({10, 16}) && !inverted.Contains({30, 24}) &&
            inverted.Contains({10, 24}) && inverted.Contains({30, 16}),
        "A two-lobed hole retains both sides of the crossing");
    for (const auto& command : inverted.Commands()) {
        for (const auto& point : command.points_) {
            Require(
                std::isfinite(point.x_) && std::isfinite(point.y_),
                "Curve operation produces finite controls");
        }
    }
}

/**
 * @brief Reject unsplit crossings, then exercise loop removal and asymmetric tangencies.
 */
void TestSimpleContours() {
    using Benchmark::Topology::Violation;
    Path bow, loop;
    bow.MoveTo({0, 0});
    bow.LineTo({24, 24});
    bow.LineTo({0, 24});
    bow.LineTo({24, 0});
    bow.Close();
    loop.MoveTo({0, 0});
    loop.CubicTo({36, 36}, {-12, 36}, {24, 0});
    loop.Close();
    Require(
        std::string_view(Violation(bow)) == "crossing" &&
            std::string_view(Violation(loop)) == "loop",
        "Independent topology check detects line and cubic self-intersections");
    for (const auto* source : {&bow, &loop}) {
        const auto output = TryCombineSimplePaths(*source, Path{}, PathOperation::UNION);
        Require(output && !*Violation(*output), "Rebuild each lobe as its own contour");
        for (int y = 0; y < 30; ++y) {
            for (int x = 0; x < 25; ++x) {
                const Point p{x + 0.17, y + 0.31};
                Require(
                    output->Contains(p) == source->Contains(p),
                    "Rebuilt lobes preserve membership");
            }
        }
    }
    Path a, b;
    a.MoveTo({26, 32});
    a.QuadraticTo({32, 31}, {38, 34});
    a.Close();
    b.MoveTo({26, 30});
    b.QuadraticTo({35, 34.5}, {44, 30});
    b.Close();
    const auto empty = TryCombineSimplePaths(a, b, PathOperation::INTERSECTION);
    Require(empty && empty->Commands().empty(), "Sheared parabola tangency has zero area");
    const auto caps = TryCombineSimplePaths(a, b, PathOperation::UNION);
    Require(
        caps && !*Violation(*caps) && caps->Contains({32, 32.5}) && caps->Contains({32, 31}),
        "Tangent quadratic caps meet without crossing");
    Path c, d;
    c.MoveTo({8, 8});
    c.CubicTo({16, 16}, {32, 40}, {56, 60});
    c.Close();
    d.MoveTo({8, 8});
    d.CubicTo({24, 24}, {40, 24}, {56, 52});
    d.Close();
    const auto pair = TryCombineSimplePaths(c, d, PathOperation::UNION);
    Require(
        pair && !pair->Commands().empty() && !*Violation(*pair),
        "Parallel cubic endpoint derivatives do not exhaust subdivision");
}

/**
 * @brief Preserve real contacts inside a monotone cubic and a thin upper lobe.
 */
void TestBooleanJunctions() {
    Path arc, triangle;
    arc.MoveTo({0, 0});
    arc.CubicTo({4, 8}, {12, 12}, {16, 16});
    arc.LineTo({16, 0});
    arc.Close();
    triangle.MoveTo({8, 9.5});
    triangle.LineTo({6, 14});
    triangle.LineTo({10, 14});
    triangle.Close();
    const auto combined = CombinePaths(arc, triangle, PathOperation::UNION);
    Require(
        std::ranges::count_if(
            combined.Commands(),
            [](const PathCommand& command) { return command.verb_ == PathVerb::CUBIC; }) == 2,
        "A contact inside a single monotone interval must survive reconstruction");
    Require(
        combined.Contains({8, 7}) && combined.Contains({8, 12}) && !combined.Contains({5, 12}),
        "The joined contours retain both filled sides");

    /*
     * Differential seed 1477 contains a narrow lobe near the top of the
     * second operand. Its membership is also checked by exact subdivision.
     */
    Path a, b;
    a.MoveTo({33.875, 60.375});
    a.CubicTo({12.625, 55.25}, {46.75, 18.8125}, {10.0625, 33.5625});
    a.CubicTo({20.9375, 16.5625}, {61.4375, 39.6875}, {3.5625, 61.1875});
    a.CubicTo({19.4375, 2.8125}, {6, 35.625}, {3.9375, 45.625});
    a.Close();
    a.AddRectangle({32.4375, 23.1875}, 10, 11);
    b.MoveTo({14.25, 60.625});
    b.LineTo({39.1875, 10.375});
    b.CubicTo({58.4375, 48.375}, {54.0625, 46.125}, {40.9375, 24.25});
    b.CubicTo({54.6875, 58.3125}, {27.4375, 52.75}, {36.375, 11.9375});
    b.Close();
    b.AddRectangle({7.875, 45.5}, 10, 11);
    constexpr Point probe{39.193000793457031, 11.35099983215332};
    Require(!a.Contains(probe) && b.Contains(probe), "Input lobe membership");
    for (auto operation :
         {PathOperation::UNION, PathOperation::REVERSE_DIFFERENCE, PathOperation::XOR}) {
        Require(
            TryCombineSimplePaths(a, b, operation).value().Contains(probe),
            "Simple operation keeps upper lobe");
    }
    for (auto operation : {PathOperation::INTERSECTION, PathOperation::DIFFERENCE}) {
        Require(
            !TryCombineSimplePaths(a, b, operation).value().Contains(probe),
            "Simple operation excludes upper lobe");
    }
}

/**
 * @brief Test true quadratic commands through the path, raster and boolean APIs.
 */
void TestQuadraticContours() {
    Path point;
    point.MoveTo({5, 7});
    point.QuadraticTo({5, 7}, {5, 7});
    point.CubicTo({5, 7}, {5, 7}, {5, 7});
    Require(!point.Contains({5, 7}), "Zero-length curves have no filled boundary");

    Path curve;
    curve.MoveTo({0, 0});
    curve.QuadraticTo({30, 60}, {60, 0});
    curve.Close();
    const auto bounds = curve.Bounds();
    Require(
        bounds && bounds->height_ == 30 && curve.Commands()[1].verb_ == PathVerb::QUADRATIC &&
            curve.Commands()[1].PointCount() == 2,
        "Native quadratic bounds and storage");
    Require(
        curve.Contains({30, 30}) && curve.Contains({30, 29.99999}) &&
            !curve.Contains({30, 30.00001}),
        "Quadratic extremum separates nearby points");
    Require(
        curve.Contains({15, 22.5}) && curve.Contains({15, 22.50001}) &&
            !curve.Contains({15, 22.5003}),
        "Quadratic boundary hits include the horizontal tolerance");
    Path cutter;
    cutter.AddRectangle({30, -1}, 31, 32);
    const auto part = CombinePaths(curve, cutter, PathOperation::INTERSECTION);
    Require(
        std::ranges::count_if(
            part.Commands(), [](const auto& c) { return c.verb_ == PathVerb::QUADRATIC; }) == 1 &&
            part.Contains({45, 22.5}) && part.Contains({45, 22.50001}) &&
            !part.Contains({45, 22.5003}),
        "Split quadratic keeps its control and endpoint tangents");
    const auto shifted = TransformPath(part, {.tx_ = 2, .ty_ = 1});
    Require(
        shifted.Contains({47, 23.5}) && shifted.Contains({47, 23.50001}) &&
            !shifted.Contains({47, 23.5003}),
        "Affine translation preserves a clipped quadratic");
    Path elevated;
    elevated.MoveTo({0, 0});
    elevated.CubicTo({20, 40}, {40, 40}, {60, 0});
    elevated.Close();
    Require(
        CombinePaths(curve, elevated, PathOperation::XOR).Commands().empty(),
        "Native and degree-elevated quadratics cancel");
    for (bool aa : {false, true}) {
        Image a(64, 64), b(64, 64);
        Paint paint;
        paint.SetColor(0xff96471a);
        paint.SetAntialias(aa);
        Canvas(a).Draw(curve, paint);
        Canvas(b).Draw(elevated, paint);
        if (aa) {
            Require(std::ranges::equal(a.Pixels(), b.Pixels()), "Antialiased degree elevation");
        } else {
            /*
             * Skia m144 subdivides these equal curves differently in binary
             * mode. CheckBinaryArches independently verifies both reference masks.
             */
            /**
             * @brief Hash the ordered coverage bits of the arch.
             * @param image Rendered white-space and ink samples.
             * @return FNV-1a digest of the complete mask.
             */
            const auto digest = [](const Image& image) {
                std::uint64_t hash = 14695981039346656037ULL;
                for (auto pixel : image.Pixels()) {
                    hash = (hash ^ (pixel != 0)) * 1099511628211ULL;
                }
                return hash;
            };
            Require(digest(a) == 0x5c2e8da55192a79eULL, "Binary quadratic subdivision");
            Require(digest(b) == 0xf16a8116d1c07bffULL, "Binary elevated cubic subdivision");
        }
    }
    Path small;
    small.AddRectangle({20, 20}, 1. / 4096, 1. / 4096);
    Require(
        small.Contains({20.0001, 20.0001}) && !small.Contains({20.0003, 20.0001}),
        "Continuous hit testing retains a rectangle narrower than the raster grid");
}

/**
 * @brief Cover partial overlap, tangency, reversed parameterization and near coincidence.
 */
void TestCurveContacts() {
    Path arch, quarter, tangent, close;
    arch.MoveTo({8, 48});
    arch.CubicTo({8, 8}, {56, 8}, {56, 48});
    arch.Close();
    quarter.MoveTo({15.5, 25.5});
    quarter.CubicTo({11, 30.5}, {8, 38}, {8, 48});
    quarter.Close();
    const auto shared = CombinePaths(arch, quarter, PathOperation::INTERSECTION);
    Require(
        shared.Contains({11, 35}) && !shared.Contains({32, 35}),
        "Partial reversed polynomial overlap clips to the smaller cap");
    Require(
        CombinePaths(quarter, arch, PathOperation::DIFFERENCE).Commands().empty(),
        "Coincident boundary leaves no sliver");
    tangent.AddRectangle({2, 2}, 60, 16);
    Require(
        CombinePaths(arch, tangent, PathOperation::INTERSECTION).Commands().empty(),
        "External tangency has zero area");
    close.MoveTo({8, 48});
    close.CubicTo({8, 8}, {56, 8.0009765625}, {56, 48});
    close.Close();
    Require(
        CombinePaths(arch, close, PathOperation::DIFFERENCE).Commands().empty(),
        "m144 classifies these nearly coincident boundaries as shared");
    const auto strip = TryCombineSimplePaths(arch, close, PathOperation::DIFFERENCE);
    Require(
        strip && strip->Contains({32, 18.00015}) && !strip->Contains({32, 18.0006}),
        "A narrow region between almost coincident curves is preserved");
    Require(
        CombinePaths(close, arch, PathOperation::DIFFERENCE).Commands().empty(),
        "A common projection has no spurious reversed sliver");
}

/**
 * @brief Checks reversed subtraction and preservation of clipped Bézier segments.
 */
void TestCurveBoolean() {
    Path a;
    Path b;
    a.AddRectangle({0, 0}, 6, 6);
    b.AddRectangle({3, 0}, 6, 6);
    Image left(10, 8);
    Image right(10, 8);
    Canvas(left).Draw(CombinePaths(a, b, PathOperation::REVERSE_DIFFERENCE), FillPaint(0xffffffff));
    Canvas(right).Draw(CombinePaths(b, a, PathOperation::DIFFERENCE), FillPaint(0xffffffff));
    Require(
        std::ranges::equal(left.Pixels(), right.Pixels()) && left.Pixels()[7] != 0 &&
            left.Pixels()[1] == 0,
        "Reverse difference subtracts the first operand from the second");

    Path hole;
    hole.AddRectangle({2, 2}, 2, 2);
    const Path ring = CombinePaths(a, hole, PathOperation::DIFFERENCE);
    Canvas(left).Clear();
    Canvas(left).Draw(ring, FillPaint(0xffffffff));
    Require(
        left.Pixels()[0] == 0xffffffff && left.Pixels()[2 * 10 + 2] == 0 &&
            std::ranges::count_if(
                ring.Commands(),
                [](const PathCommand& command) { return command.verb_ == PathVerb::CLOSE; }) == 2,
        "Contained rectangle subtraction generates a separate hole contour");

    Path touching;
    touching.AddRectangle({6, 6}, 3, 3);
    const auto compatible = CombinePaths(a, touching, PathOperation::UNION);
    Require(
        compatible.Commands().size() == 10 && compatible.Commands()[3].points_[0].x_ == 6 &&
            compatible.Commands()[3].points_[0].y_ == 6 &&
            compatible.Commands()[7] == compatible.Commands()[3] &&
            compatible.Commands().back().verb_ == PathVerb::CLOSE && compatible.Contains({3, 3}) &&
            compatible.Contains({7, 7}) && !compatible.Contains({3, 7}) &&
            !compatible.Contains({7, 3}),
        "Compatible traversal visits the shared corner twice");
    const auto simple = TryCombineSimplePaths(a, touching, PathOperation::UNION);
    Require(simple.has_value(), "Simple corner union");
    const auto& pointUnion = *simple;
    Require(
        pointUnion.Commands().size() == 12 && pointUnion.Commands()[5].verb_ == PathVerb::CLOSE &&
            pointUnion.Commands()[6].verb_ == PathVerb::MOVE &&
            !*Benchmark::Topology::Violation(pointUnion) &&
            pointUnion.Commands().back().verb_ == PathVerb::CLOSE && pointUnion.Contains({3, 3}) &&
            pointUnion.Contains({7, 7}) && !pointUnion.Contains({3, 7}) &&
            !pointUnion.Contains({7, 3}),
        "Corner contact preserves two simple rectangular boundaries");

    Path curve;
    curve.MoveTo({9, 2});
    curve.CubicTo({14, 2}, {17, 6}, {17, 10});
    curve.CubicTo({17, 14}, {14, 18}, {9, 18});
    curve.CubicTo({4, 18}, {1, 14}, {1, 10});
    curve.CubicTo({1, 6}, {4, 2}, {9, 2});
    curve.Close();

    Path clip;
    clip.AddRectangle({6, 0}, 20, 20);
    const auto clipped = CombinePaths(curve, clip, PathOperation::INTERSECTION);
    Require(
        std::ranges::any_of(
            clipped.Commands(),
            [](const PathCommand& command) { return command.verb_ == PathVerb::CUBIC; }),
        "Rectangle intersection retains cubic curve segments");
    Require(
        !clipped.Commands().empty() && clipped.Commands().back().verb_ == PathVerb::CLOSE,
        "Curve intersection closes the retained contour");

    Image  direct(20, 20);
    Image  result(20, 20);
    Canvas expected(direct);
    expected.Clip(clip);
    expected.Draw(curve, FillPaint(0xffffffff));
    Canvas(result).Draw(clipped, FillPaint(0xffffffff));
    Require(
        result.Pixels()[10 * 20 + 3] == 0 && result.Pixels()[10 * 20 + 9] == 0xffffffff,
        "Clipped curve has the expected interior");
    for (std::size_t i = 0; i < direct.Pixels().size(); ++i) {
        const int first  = direct.Pixels()[i] >> 24;
        const int second = result.Pixels()[i] >> 24;
        Require(
            std::abs(first - second) <= 16,
            "Clipped curve and direct raster agree within path tolerance");
    }
}

/**
 * @brief Confirms row scheduling does not change Gaussian output at worker band boundaries.
 */
void TestBlurBands() {
    constexpr int kWidth  = 608;
    constexpr int kHeight = 435;
    Image         source(kWidth, kHeight);
    for (std::size_t x = 0; x < source.Pixels().size(); ++x) {
        const auto alpha   = static_cast<unsigned>((x ^ (x / kWidth)) & 255);
        source.Pixels()[x] = (alpha << 24) | ((alpha / 3) << 16) | (alpha / 5);
    }
    const GaussianBlur blur(2.0, 0.0, BlurQuality::EXACT, BlurEdge::CLAMP);
    const auto         image = blur.Apply(source);
    Image              row(kWidth, 1);
    Image              expected(kWidth, 1);

    /*
     * A single row uses the serial path. Use a height not divisible by four
     * to verify the scheduling remainder along with the final row.
     */
    for (const int y : {0, 108, 109, 216, 217, 218, 326, 327, 434}) {
        const auto offset = static_cast<std::size_t>(y * kWidth);
        std::ranges::copy(source.Pixels().subspan(offset, kWidth), row.Pixels().begin());
        blur.Apply(row, expected);
        Require(
            std::ranges::equal(image->Pixels().subspan(offset, kWidth), expected.Pixels()),
            "Large blur bands agree with serial filtering");
    }
}

/**
 * @brief Captures a frame at the same presentation boundary used by native adapters.
 */
class CaptureWindow final : public WindowSurface {
public:

    /**
     * @brief Returns a mutable test extent established by the caller.
     * @return Width and height of the simulated window.
     */
    std::pair<int, int> PixelSize() const override {
        return extent_;
    }

    /**
     * @brief Copies pixels to simulate presentation into the window.
     * @param image Submitted image borrowed only for this call.
     */
    void Present(const Image& image) override {
        pixels_.assign(image.Pixels().begin(), image.Pixels().end());
    }

    /**
     * @brief Configured drawable extent reported by the test adapter.
     */
    std::pair<int, int> extent_{4, 3};

    /**
     * @brief Premultiplied frame captured from the latest presentation call.
     */
    std::vector<std::uint32_t> pixels_;
};

/**
 * @brief Verifies direct and staged memory targets, pixel formats and paint preservation.
 */
void TestMemoryAndPaint() {
    /*
     * Verify both packed and cache-line-aligned row widths.
     */
    Image aligned(16, 2);
    Image narrow(15, 2);
    Require(
        aligned.Alignment() == 64 && aligned.RowAlignment() == 64 && aligned.RowBytes() == 64 &&
            narrow.Alignment() == 64 && narrow.RowAlignment() == 4,
        "Owned raster reports base and row alignment");
    std::array<std::uint32_t, 24> native{};
    auto                          canvas = Platform::CreateCanvas(6, 4, native);
    Paint                         brush;
    const auto                    nativeInfo = canvas.GetInfo();
    Require(
        nativeInfo.width_ == 6 && nativeInfo.height_ == 4 && nativeInfo.raster_stride_ == 24 &&
            nativeInfo.target_ == CanvasTarget::DIRECT_MEMORY &&
            nativeInfo.output_format_ == PixelFormat::ARGB32_PREMULTIPLIED,
        "Canvas native memory metadata");
    brush.SetColor(255, 0, 0, 128);
    brush.SetAntialias(false);
    brush.SetStrokeWidth(2.0);
    brush.SetStyle(PaintStyle::FILL_AND_STROKE);
    canvas.DrawRect({1, 1, 3, 2}, brush);
    Require(
        native[8] == 0x80800000 && native[0] == 0x80800000 && native[5] == 0,
        "Explicit reusable paint draws into caller memory without changing active configuration");

    /*
     * A strided straight-alpha canvas imports existing content and exports
     * only live pixels. Its padding bytes never belong to a frame.
     */
    std::array<std::uint8_t, 24> bytes{};
    bytes[8]      = 0xda;
    bytes[20]     = 0xba;
    auto straight = Canvas::ForMemory({bytes, 2, 2, 12, PixelFormat::RGBA8888});
    straight.SetSubpixelOrder(SubpixelOrder::HORIZONTAL_BGR);
    const auto externalInfo = straight.GetInfo();
    Require(
        externalInfo.raster_stride_ == 8 && externalInfo.output_stride_ == 12 &&
            externalInfo.output_format_ == PixelFormat::RGBA8888 &&
            externalInfo.subpixel_order_ == SubpixelOrder::HORIZONTAL_BGR,
        "Canvas exposes packed format separately from subpixel metadata");
    Paint green;
    green.SetColor(0, 255, 0, 128);
    straight.DrawRect({0, 0, 2, 2}, green);
    Require(bytes[3] == 0, "Strided external memory changes only on flush");
    straight.Flush();
    Require(
        bytes[1] == 255 && bytes[3] == 128 && bytes[13] == 255 && bytes[15] == 128 &&
            bytes[8] == 0xda && bytes[20] == 0xba,
        "RGBA export preserves alpha and row padding");

    std::array<std::uint16_t, 2> rgb565{};
    auto colors  = std::span(reinterpret_cast<std::uint8_t*>(rgb565.data()), sizeof(rgb565));
    auto reduced = Canvas::ForMemory({colors, 2, 1, 0, PixelFormat::RGB565});
    reduced.DrawRect({0, 0, 1, 1}, FillPaint(0xffff0000));
    reduced.DrawRect({1, 0, 1, 1}, FillPaint(0xff0000ff));
    reduced.Flush();
    Require(rgb565[0] == 0xf800 && rgb565[1] == 0x001f, "RGB565 uses native packed bit layout");
}

/**
 * @brief Checks window submission and the ESP32 RGB565 callback contract.
 */
void TestSurfaces() {
    CaptureWindow window;
    auto          canvas = Canvas::ForWindow(window);
    canvas.Clear(0xff205080);
    canvas.Flush();
    Require(
        window.pixels_.size() == 12 && window.pixels_.front() == 0xff205080,
        "Canvas sends a native pixel image at the window presentation boundary");
    window.extent_ = {8, 3};
#if !defined(XOS_PICASSO_NO_EXCEPTIONS)
    bool resized = false;
    try {
        canvas.Flush();
    } catch (const std::runtime_error&) {
        resized = true;
    }
    Require(resized, "Resized surface rejects a stale framebuffer");
#endif

    std::array<std::uint8_t, 8> frameBytes{};
    bool                        presented      = false;
    auto                        displayAdapter = Platform::CreateCanvas(
        {frameBytes, 2, 1, 0, PixelFormat::RGBA8888, SubpixelOrder::VERTICAL_RGB},
        [](void* context, const PixelBuffer& buffer) {
            *static_cast<bool*>(context) = buffer.bytes_[0] == 0x20 && buffer.bytes_[3] == 0xff;
        },
        &presented);
    displayAdapter.Clear(0xff205080);
    displayAdapter.Flush();
    const auto displayInfo = displayAdapter.GetInfo();
    Require(
        presented && displayInfo.target_ == CanvasTarget::WINDOW &&
            displayInfo.output_stride_ == 8 &&
            displayInfo.output_format_ == PixelFormat::RGBA8888 &&
            displayInfo.subpixel_order_ == SubpixelOrder::VERTICAL_RGB,
        "Platform framebuffer factory and display metadata");

#if defined(XOS_PICASSO_HAS_ESP32_DISPLAY)
    std::array<std::uint16_t, 2> dma{};
    bool                         submitted = false;
    Esp32DisplaySurface          panel(
        2,
        1,
        dma,
        &submitted,
        [](void* context, std::span<const std::uint16_t> pixels, int width, int height) {
            *static_cast<bool*>(context) = width == 2 && height == 1 && pixels.size() == 2 &&
                                           pixels[0] == 0xf800 && pixels[1] == 0x07e0;
        });
    auto display = Canvas::ForWindow(panel);
    display.DrawRect({0, 0, 1, 1}, FillPaint(0xffff0000));
    display.DrawRect({1, 0, 1, 1}, FillPaint(0xff00ff00));
    display.Flush();
    Require(submitted, "ESP32 transfer callback sees caller-owned RGB565 storage");
#endif
}

/**
 * @brief Checks PNG memory encoding and filesystem output from Canvas.
 */
void TestPngOutput() {
    /*
     * This raster crosses the stored DEFLATE block limit. A partially
     * transparent color also exercises lossless unpremultiplication on export.
     */
    Image  image(129, 130);
    Canvas canvas(image);
    canvas.Clear(0x80321008);
    canvas.DrawRect({128, 129, 1, 1}, FillPaint(0xff00ff00));
    const auto                            png = canvas.EncodePng();
    constexpr std::array<std::uint8_t, 8> signature{137, 80, 78, 71, 13, 10, 26, 10};
    Require(
        png.size() > 65535 && std::ranges::equal(signature, std::span(png).first(signature.size())),
        "PNG memory output contains signature and a multi-block stream");
#if defined(XOS_PICASSO_HAS_IMAGE_LOAD)
    const auto decoded = Image::Decode(png);
    Require(
        decoded->Width() == image.Width() && decoded->Height() == image.Height() &&
            std::ranges::equal(decoded->Pixels(), image.Pixels()),
        "Multi-chunk PNG round trip");
#if defined(XOS_PICASSO_HAS_FILE_IO)
    if (const auto* scratch = std::getenv("NXR_TEST_RUN_DIR")) {
        const auto path = std::filesystem::path(scratch) / "picasso-保存.png";
        canvas.SavePng(path);
        const auto loaded = Image::Load(path);
        Require(
            std::ranges::equal(loaded->Pixels(), image.Pixels()), "Canvas saves a native-path PNG");
    }
#endif
#endif
}

#if defined(XOS_PICASSO_HAS_FONTS)
/**
 * @brief Checks TrueType lookup, metrics, layered geometry and truncation handling.
 */
void TestFont() {
    const auto     bytes = Benchmark::MakeTestFont();
    Image          immediate(96, 32), replayed(96, 32);
    Canvas         direct(immediate), replayCanvas(replayed);
    CanvasRecorder recorder(96, 32);
    {
        TrueTypeFont temporary(bytes);
        GlyphCache   glyphs(temporary);
        direct.DrawText("AABA", {3.25, 18}, glyphs);
        recorder.GetCanvas()->DrawText("AABA", {3.25, 18}, glyphs);
    }
    recorder.Finish().Replay(replayCanvas);
    Require(
        std::ranges::equal(immediate.Pixels(), replayed.Pixels()),
        "Recorded text survives font and cache destruction");
    auto owned = bytes;
    auto font  = TrueTypeFont::FromMemory(owned);
    std::ranges::fill(owned, 0);
    const auto metrics = font.Metrics(20);
    Require(
        metrics.ascent_ == 15 && metrics.descent_ == 5 && metrics.line_gap_ == 0 &&
            metrics.line_height_ == 20,
        "owned memory font and baseline metrics");
#if defined(XOS_PICASSO_HAS_FILE_IO)
    if (const auto* scratch = std::getenv("NXR_TEST_RUN_DIR")) {
        const auto    path = std::filesystem::path(scratch) / std::filesystem::path(u8"字形.ttf");
        std::ofstream file(path, std::ios::binary);
        file.write(
            reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        file.close();
        const auto loaded = TrueTypeFont::FromFile(path);
        Require(
            loaded.GlyphIndex(U'A') == font.GlyphIndex(U'A') &&
                loaded.HorizontalAdvance(1, 12.5) == font.HorizontalAdvance(1, 12.5),
            "file and memory fonts agree");
    }
#endif
    Require(
        font.GlyphIndex(U'A') == 1 && font.GlyphIndex(U'\U00010400') == 2 &&
            font.GlyphIndex(U'B') == 0,
        "TrueType Unicode cmap and missing glyph");
    Require(font.HorizontalAdvance(2, 16.0) == 16.0, "Shared TrueType advance width");
    const auto basic   = font.GlyphPath(1, {0.0, 8.0}, 8.0);
    const auto layered = font.GlyphPath(2, {0.0, 8.0}, 8.0);
    Image      image(8, 8);
    Canvas(image).Draw(basic, FillPaint(0xffffffff));
    Require(image.Pixels()[56] == 0xffffffff, "TrueType simple glyph outline");
    Canvas(image).Clear();
    Canvas(image).Draw(layered, FillPaint(0xffffffff));
    Require(
        image.Pixels()[56] == 0 && image.Pixels()[58] == 0xffffffff,
        "TrueType scaled and translated component");
    /*
     * Retained outlines can survive collisions and can be placed via Canvas.
     */
    GlyphCache cache(font, {.mapping_entries_ = 2, .outline_entries_ = 1, .scaled_entries_ = 1});
    const auto block = cache.MeasureText("A\nA", {.size_ = 8, .line_height_ = 16});
    Require(
        block.first_baseline_ == 10 && block.last_baseline_ == 26 && block.height_ == 32,
        "line baselines relative to layout top");
    for (const auto mode : {Antialias::GRAY, Antialias::NONE}) {
        const Point phase{0.25, 0.5};
        const auto  mask = cache.Mask(1, 8, phase, mode);
        Require(
            mask && mask->Info().advance_ == 8 && mask->Info().bounds_.top_ < 0 &&
                mask->RowBytes() == static_cast<std::size_t>(mask->Width()),
            "A8 glyph metrics");
        const auto initial = cache.Stats();
        Require(
            cache.Mask(1, 8, phase, mode) == mask &&
                cache.Stats().mask_hits_ == initial.mask_hits_ + 1,
            "identical subpixel glyph reuses bitmap");
        Image expected(mask->Width(), mask->Height());
        Paint white = FillPaint(0xffffffff);
        white.SetAntialias(mode);
        Canvas(expected).Draw(
            *cache.Outline(1, 8),
            {phase.x_ - mask->Info().bounds_.left_, phase.y_ - mask->Info().bounds_.top_},
            white);
        for (int y = 0; y < mask->Height(); ++y) {
            for (int x = 0; x < mask->Width(); ++x) {
                Require(
                    mask->Row(y)[x] == (expected.Row(y)[x] >> 24),
                    "glyph mask matches vector coverage");
            }
        }
    }
    GlyphCache limited(font, {.mask_entries_ = 1, .mask_bytes_ = 100, .max_mask_pixels_ = 200});
    const auto stable     = limited.Mask(1, 8);
    const auto otherPhase = limited.Mask(1, 8, {0.5, 0});
    Require(
        stable && otherPhase && stable != otherPhase && limited.Stats().mask_entries_ == 1 &&
            limited.Stats().mask_evictions_ == 1 && limited.Stats().mask_bytes_ <= 100 &&
            !limited.Mask(1, 32) && stable->Row(0).size() == 8,
        "mask byte budget and retained lifetime");
    const TextOptions textStyle{
        .size_ = 8, .max_width_ = 24, .line_height_ = 10, .align_ = TextAlign::RIGHT};
    const TextLayout layout("AA A\r\n\nA", cache, textStyle);
    Require(
        layout.Lines().size() == 4 && layout.Width() == 16 && layout.Height() == 40 &&
            layout.Lines()[0].x_ == 8 && layout.Lines()[1].byte_start_ == 3 &&
            layout.Lines()[2].width_ == 0 && layout.Lines()[3].baseline_ == 30,
        "wrapped text line metrics");
    Require(
        TextLayout("AAAA", cache, {.size_ = 8, .max_width_ = 4}).Lines().size() == 4 &&
            TextLayout("", cache).Lines().empty() && TextLayout("A\n", cache).Lines().size() == 2,
        "overwide glyph and empty lines");
    Require(
        TextLayout("A\tA", cache, {.size_ = 8}).Width() == 40 &&
            TextLayout("A\xf0\x90\x90\x80", cache, {.size_ = 8}).Width() == 16 &&
            TextLayout("\xc0", cache, {.size_ = 8}).Width() == 8,
        "UTF-8 and tabs");
    /*
     * Compare the metrics-only pass with retained layouts for integer and fractional wrapping,
     * word breaks, UTF-8 separators, trailing newlines, tabs and an overwide single glyph.
     */
    constexpr std::array<std::string_view, 9> kTextCases{
        "", "A", "AA A", "A\r\n\nA", "A\n", "A\tA", " 中文文字", "   A  A ", "A\xc0"};
    for (const auto text : kTextCases) {
        for (const double width : {1.0, 8.0, 16.0, 23.5, 24.0, 128.0}) {
            const TextOptions options{
                .size_ = 8, .max_width_ = width, .line_height_ = 10, .align_ = TextAlign::CENTER};
            const auto       measured = TextLayout::Measure(text, cache, options);
            const TextLayout retained(text, cache, options);
            Require(
                measured.width_ == retained.Width() && measured.height_ == retained.Height() &&
                    measured.line_count_ == retained.Lines().size(),
                "metrics-only layout agrees");
        }
    }
    const auto narrow = TextLayout::Measure("中文文字", cache, {.size_ = 8, .max_width_ = 16});
    const auto wide   = TextLayout::Measure("中文文字", cache, {.size_ = 8, .max_width_ = 32});
    Require(
        narrow.width_ == 16 && narrow.height_ == 16 && narrow.line_count_ == 2 &&
            wide.width_ == 32 && wide.height_ == 8 && wide.line_count_ == 1,
        "UTF-8 width constraint changes line count and height");
    std::string edited     = "AA";
    const auto  firstLabel = cache.Layout(edited, textStyle);
    Require(
        cache.Layout(edited, textStyle) == firstLabel, "unchanged label shares immutable layout");
    edited[0] = ' ';
    Require(
        cache.Layout(edited, textStyle) != firstLabel && firstLabel->Lines().size() == 1,
        "editing a borrowed string invalidates the cache and preserves earlier layouts");
    const auto previous = cache.Layout(edited, textStyle);
    auto       centered = textStyle;
    centered.align_     = TextAlign::CENTER;
    Require(cache.Layout(edited, centered) != previous, "alignment is part of the label cache key");
    GlyphCache noLabels(font, {.max_layout_bytes_ = 0});
    Require(noLabels.Layout("A") != noLabels.Layout("A"), "text layout retention can be disabled");
    Image textImage(40, 48), expectedText(40, 48);
    Paint textPaint = FillPaint(0xff84c763);
    Canvas(textImage).DrawText("AA A\r\n\nA", {1, 8}, cache, textPaint, textStyle);
    Canvas controlText(expectedText);
    for (const Point baseline : std::array<Point, 4>{
             {{9, 8}, {17, 8}, {17, 18}, {17, 38}}
    }) {
        controlText.Draw(font.GlyphPath(1, baseline, 8), textPaint);
    }
    Require(
        std::ranges::equal(textImage.Pixels(), expectedText.Pixels()),
        "painted text matches positioned glyphs");
    Canvas textCanvas(textImage);
    textCanvas.Clear();
    controlText.Clear();
    textPaint.SetStyle(PaintStyle::STROKE);
    textPaint.SetStrokeWidth(1.5);
    textCanvas.Clip(Region(PixelRect{8, 2, 20, 25}));
    controlText.Clip(Region(PixelRect{8, 2, 20, 25}));
    textCanvas.DrawText(layout, {1, 8}, textPaint);
    controlText.Draw(layout.Outline(), {1, 8}, textPaint);
    Require(
        std::ranges::equal(textImage.Pixels(), expectedText.Pixels()) &&
            std::ranges::any_of(textImage.Pixels(), [](auto pixel) { return pixel != 0; }),
        "retained text uses clip and stroke paint");
    const auto       placed = layout.ToPath({1, 8});
    const std::array dashes{2.0, 1.5, 3.0};
    for (const auto dashed : {false, true}) {
        StrokeStyle style{.width_ = 1.5, .cap_ = LineCap::ROUND, .join_ = LineJoin::ROUND};
        if (dashed) {
            style.dashes_      = dashes;
            style.dash_offset_ = -1;
        }
        const auto expanded = placed.ToStrokePath(style);
        Image      native(40, 48), exported(40, 48);
        Paint      stroke = FillPaint(0xffffffff);
        stroke.SetStrokeStyle(style);
        stroke.SetStyle(PaintStyle::STROKE);
        Canvas(native).Draw(placed, stroke);
        Canvas(exported).Draw(expanded, FillPaint(0xffffffff));
        Require(
            std::ranges::equal(native.Pixels(), exported.Pixels()),
            "solid or dashed text stroke path reproduces winding pixels");
    }
    for (const auto mode : {Antialias::GRAY, Antialias::NONE}) {
        const TextOptions tight{
            .size_ = 8, .max_width_ = 18, .line_height_ = 3, .align_ = TextAlign::CENTER};
        Paint ink = FillPaint(0x80502030);
        ink.SetOpacity(193);
        ink.SetAntialias(mode);
        for (const auto text : {"AA A", "AAA", "A\tA", "AA A"}) {
            Image  actual(40, 32), reference(40, 32);
            Canvas painted(actual), control(reference);
            painted.Clear(0xff126485);
            control.Clear(0xff126485);
            painted.DrawText(text, {2.25, 9.5}, cache, ink, tight);
            control.Draw(TextLayout(text, cache, tight).ToPath({2.25, 9.5}), ink);
            Require(
                std::ranges::equal(actual.Pixels(), reference.Pixels()),
                "changing subpixel label and overlapping lines match original vector output");
        }
    }
    Require(
        cache.GlyphIndex(U'A') == 1 && cache.GlyphIndex(U'B') == 0 && cache.GlyphIndex(U'A') == 1,
        "Glyph lookup caches resolved and missing scalars");
    const auto first = cache.Outline(1, 8.0);
    Require(first == cache.Outline(1, 8.0), "Sized glyph cache hit");
    const auto second = cache.Outline(1, 16.0);
    Require(second != first && cache.Outline(1, 8.0) != first, "Sized glyph cache eviction");
    GlyphCache uncached(font, {.mapping_entries_ = 0, .outline_entries_ = 0, .scaled_entries_ = 0});
    const auto independent = uncached.Outline(1, 8.0);
    Require(independent != uncached.Outline(1, 8.0), "Glyph cache capacities can be disabled");
    /**
     * @brief Checks that two glyph commands have equivalent geometry.
     * @param a First command.
     * @param b Second command.
     * @return Whether the verbs and coordinates agree.
     */
    const auto matches = [](const PathCommand& a, const PathCommand& b) {
        return a.verb_ == b.verb_ && std::ranges::equal(a.points_, b.points_, [](Point x, Point y) {
                   return std::abs(x.x_ - y.x_) < 1e-12 && std::abs(x.y_ - y.y_) < 1e-12;
               });
    };
    Require(
        std::ranges::equal(first->Commands(), independent->Commands(), matches),
        "Cached and direct outline agreement");
    Canvas canvas(image);
    canvas.Clear();
    canvas.SetTransform({.ty_ = 8});
    canvas.Draw(*first, FillPaint(0xffffffff));
    Require(image.Pixels()[56] == 0xffffffff, "Retained glyph outline draws after eviction");
#if !defined(XOS_PICASSO_NO_EXCEPTIONS)
    bool rejected = false;
    try {
        TrueTypeFont truncated(std::span<const std::uint8_t>(bytes).first(bytes.size() - 1));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected, "Truncated font table rejected");
#endif
}
#endif

/**
 * @brief Verifies that binary clip coverage survives a later antialiased draw.
 */
void TestClipPaintAntialias() {
    Image  image(24, 24);
    Canvas canvas(image);
    Path   clip;
    clip.AddRectangle({5.25, 5.75}, 10.5, 9.5);
    Paint clipPaint;
    clipPaint.SetAntialias(false);
    canvas.Save();
    canvas.Clip(clip, clipPaint);
    canvas.DrawRect(0, 0, 24, 24, FillPaint(0xffffffff));
    for (int y = 0; y < 24; ++y) {
        for (int x = 0; x < 24; ++x) {
            const bool covered = x >= 5 && x < 16 && y >= 6 && y < 15;
            Require(
                image.Pixels()[y * 24 + x] == (covered ? 0xffffffffu : 0u),
                "Binary clip captures pixel coverage independently of draw antialiasing");
        }
    }
    Require(canvas.Restore() && !canvas.HasClip(), "Saved state restores the prior clip");
}

#if defined(XOS_PICASSO_HAS_SVG)
/**
 * @brief Verifies vector paths, local references, opacity and scoped SVG viewports.
 */
void TestSvgDocument() {
    /*
     * Separately scoped elements verify that <use> style inheritance and transform order
     * survive document compilation. Exact samples are taken away from antialiased edges.
     */
    const auto icon = SvgDocument::Parse(R"SVG(
      <?xml version="1.0"?>
      <svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20">
        <defs>
          <path id="ring" d="M1,1h8v8h-8z m2,2v4h4v-4z"/>
          <clipPath id="trim"><rect x="10" y="0" width="10" height="10"/></clipPath>
        </defs>
        <use href="#ring" fill="&#35;00f" fill-rule="evenodd"/>
        <g color="lime" clip-path="url(#trim)" opacity="50%">
          <rect x="10" width="10" height="10" fill="red" style="fill:currentColor"/>
          <rect x="14" width="6" height="12" fill="blue"/>
        </g>
        <svg x="0" y="10" width="10" height="10" viewBox="0 0 5 5">
          <circle cx="2.5" cy="2.5" r="2" fill="rgb(255 0 0)" />
        </svg>
        <g transform="translate(10 10) scale(2)">
          <path d="M1 3 A2 2 0 015 3 A2 2 0 011 3 z" fill="#ff00ff"/>
        </g>
      </svg>)SVG");
    Image      image(64, 40);
    Canvas     canvas(image);
    canvas.Concat({.tx_ = 2.0});
    icon.Draw(canvas, {2, 0, 60, 40});

    /**
     * @brief Reads the root surface in device coordinates.
     * @param x Horizontal device coordinate.
     * @param y Vertical device coordinate.
     * @return Premultiplied pixel.
     */
    const auto pixel = [&](int x, int y) { return image.Pixels()[y * image.Width() + x]; };
    Require(pixel(8, 8) == 0, "SVG xMidYMid meet places the square in the destination center");
    Require(pixel(18, 4) == 0xff0000ff, "SVG relative commands and document-local use");
    Require(pixel(23, 10) == 0, "SVG even-odd fill keeps the referenced hole");
    Require(pixel(39, 6) == 0x80008000, "SVG currentColor and inline style precedence");
    Require(pixel(45, 6) == 0x80000080, "SVG opacity composites overlapped children just once");
    Require(pixel(47, 21) == 0, "SVG group clip limits descendants");
    Require(pixel(24, 30) == 0xffff0000, "SVG nested viewport scales the circle");
    Require(pixel(46, 32) == 0xffff00ff, "SVG compact arc flags and transform ordering");
    Require(!canvas.HasClip(), "SVG drawing restores the incoming clip");
    canvas.DrawRect(0, 0, 1, 1, FillPaint(0xffffffff));
    Require(pixel(2, 0) == 0xffffffff && pixel(0, 0) == 0, "SVG drawing restores the transform");
}

/**
 * @brief Checks object-relative clipping and its coverage on a transformed group.
 */
void TestSvgObjectClip() {
    const auto document = SvgDocument::Parse(R"SVG(
      <svg viewBox="0 0 20 20">
        <defs>
          <clipPath id="right" clipPathUnits="objectBoundingBox">
            <rect x="50%" width="50%" height="100%"/>
          </clipPath>
        </defs>
        <g transform="translate(2 2)" clip-path="url(#right)">
          <rect x="2" y="2" width="12" height="8" fill="#af0"/>
        </g>
      </svg>)SVG");
    Image      image(20, 20);
    Canvas     canvas(image);
    document.Draw(canvas);
    Require(image.Pixels()[8 * 20 + 9] == 0, "SVG bounding-box clip crops the left half");
    Require(
        image.Pixels()[8 * 20 + 10] == 0xffaaff00, "SVG bounding-box clip draws the right half");
}

/**
 * @brief Checks gradient coordinates, reference inheritance and straight color interpolation.
 */
void TestSvgGradients() {
    const auto document = SvgDocument::Parse(R"SVG(
      <svg viewBox="0 0 16 12">
        <defs>
          <linearGradient id="colors">
            <stop offset="0" stop-color="red" stop-opacity="0"/>
            <stop offset="100%" style="stop-color:blue; stop-opacity:1"/>
          </linearGradient>
          <linearGradient id="shaded" href="#colors" gradientTransform="scale(0.5)"/>
          <radialGradient id="elliptic">
            <stop offset="0" stop-color="white"/><stop offset="1" stop-color="black"/>
          </radialGradient>
          <linearGradient id="vertical" gradientUnits="userSpaceOnUse" x2="0" y2="4">
            <stop offset="0" stop-color="black"/><stop offset="1" stop-color="white"/>
          </linearGradient>
        </defs>
        <g transform="translate(2 0)">
          <rect width="10" height="3" fill="url(#shaded)"/>
          <rect y="4" width="10" height="4" fill="url(#elliptic)"/>
        </g>
        <g opacity=".5" transform="translate(13 2)">
          <rect width="2" height="4" fill="url(#vertical)"/>
        </g>
      </svg>)SVG");
    Image      image(32, 24);
    Canvas     canvas(image);
    document.Draw(canvas);
    const auto pixels = image.Pixels();
    Require(pixels[0] == 0, "SVG gradient placement preserves empty pixels");
    Require(
        pixels[1 * 32 + 8] == 0x733f0034, "SVG interpolates straight color before premultiplying");
    Require(pixels[1 * 32 + 14] == 0xff0000ff, "SVG inherited gradient applies its own transform");
    Require((pixels[11 * 32 + 13] & 255) > 215, "SVG bounding-box radial center stays bright");
    Require((pixels[8 * 32 + 4] & 255) == 0, "SVG bounding-box radial gradient is elliptical");
    Require(pixels[8 * 32 + 27] == 0x80484848, "SVG user-space gradient survives cropped opacity");
}

/**
 * @brief Verifies the other path verbs and rejects misleading unsupported output.
 */
void TestSvgPathAndErrors() {
    const auto doc = SvgDocument::Parse(R"SVG(
      <s:svg xmlns:s="http://www.w3.org/2000/svg" width="24" height="24">
        <s:path d="M+2e0 12 c2-8 4-8 6 0 s4 8 6 0 q2-6 4 0 t4 0"
                fill="none" stroke="rgba(100%,0%,0%,1)" stroke-width="2"/>
        <s:rect x="2" y="17" width="20" height="5" rx="2" fill="#00f8"/>
      </s:svg>)SVG");
    Image      image(24, 24);
    Canvas     canvas(image);
    doc.Draw(canvas);
    Require(image.Pixels()[6 * 24 + 5] == 0xffff0000, "SVG cubic and stroke color");
    Require(image.Pixels()[20 * 24 + 8] == 0x88000088, "SVG rounded rectangle and hex alpha");
    Require(image.Pixels()[17 * 24 + 2] != 0x88000088, "SVG rounded corner coverage");

#if !defined(XOS_PICASSO_NO_EXCEPTIONS)
    constexpr std::string_view kRejected[] = {
        "<svg><path d='L1 1'/></svg>",
        "<svg><path d='M,1 1'/></svg>",
        "<svg><g></svg>",
        "<svg><rect width='1' height='1' mask='url(#mask)'/></svg>",
        "<svg><g id='recursive'><use href='#recursive'/></g></svg>",
        "<svg><text x='1' y='1'>text</text></svg>",
    };
    for (const auto input : kRejected) {
        bool rejected = false;
        try {
            static_cast<void>(SvgDocument::Parse(input));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        Require(rejected, "Malformed or unsupported SVG fails explicitly");
    }
#endif
}
#endif

}

/**
 * @brief Runs the Picasso correctness checks.
 * @return Success or a nonzero status after reporting the failed invariant.
 */
int main() {
    try {
        TestComposite();
        TestOperatorFixtures();
        TestSolidFillSpans();
        TestPackedRows();
        TestMaskAndPaint();
        TestImagePatterns();
        TestPathQueries();
        XOS::Picasso::Benchmark::TestRegions();
        TestStridedRasterWrites();
        TestWideSolidCoverage();
        XOS::Picasso::Benchmark::TestRecorder();
        XOS::Picasso::Benchmark::TestVerifiedBlur();
#if defined(XOS_PICASSO_HAS_CORE_VIDEO)
        XOS::Picasso::Benchmark::TestPixelBuffers();
#endif
        TestPolygonConstruction();
        TestBinaryTiles();
        TestCurveOperations();
        TestChangingCurves();
        TestBooleanFixtures();
        TestShadowEdges();
        TestInversion();
        TestAntialias();
        TestNestedBands();
        TestCoverageJunctions();
        TestCoverageCubics();
        TestReverseDifferenceArea();
        TestPaths();
        TestCoincidentStrokeUnion();
        TestStroke();
        TestGradientAndCanvas();
        TestCoverageModes();
        TestCoverageTies();
        TestLayers();
        TestResetTransform();
        TestLayerFilters();
#if defined(XOS_PICASSO_HAS_GLM)
        TestGlm();
#endif
        TestImages();
        TestEffects();
        XOS::Picasso::Benchmark::TestImageEffects();
        TestGradientSpans();
        TestSnapshotBlur();
        TestCoverageReuse();
        TestSparseCoverageColumns();
        TestMovingStrokeCoverage();
        TestDashPhaseAtCubicJoins();
        TestSquareDashDots();
        TestDashGroupCoverage();
        TestGaussianRounding();
        TestBlurBands();
        TestIntegerClipFastPath();
        TestClipPaintAntialias();
#if defined(XOS_PICASSO_HAS_SVG)
        TestSvgDocument();
        TestSvgGradients();
        TestSvgObjectClip();
        TestSvgPathAndErrors();
#endif
        TestPathPlacement();
        TestRectangleArrangements();
        TestContourContracts();
        TestCurveContacts();
        TestQuadraticContours();
        TestSimpleContours();
        TestBooleanJunctions();
        TestCurveBranches();
        TestBooleanResultOwnership();
        TestRepeatedBooleanCoverage();
        TestCoverageHistory();
        TestCurveBoolean();
        TestIntersectionReuse();
        TestMemoryAndPaint();
        TestSurfaces();
        XOS::Picasso::Benchmark::TestPortableSmoke();
        TestPngOutput();
#if defined(XOS_PICASSO_HAS_FONTS)
        TestFont();
#endif
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
