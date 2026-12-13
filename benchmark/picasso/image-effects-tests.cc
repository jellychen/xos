/**
 * @file image-effects-tests.cc
 * @brief Independent pixel, ownership and effect ordering checks for CPU and recorded draws.
 */

#include "components/picasso/picasso.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace XOS::Picasso::Benchmark {
namespace {

/**
 * @brief Preserve checks in release builds.
 * @param valid Required rendering invariant.
 * @param message Failure diagnostic.
 * @throws std::runtime_error On a failed check.
 */
void Check(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Check a known source and output without going through the drawing compositor.
 * @param filter Straight RGBA transformation.
 * @param input Premultiplied input word.
 * @param expected Independently calculated ARGB result.
 * @throws std::runtime_error On aliasing or channel errors.
 */
void CheckPixel(const ColorFilter& filter, std::uint32_t input, std::uint32_t expected) {
    Image source(1, 1), target(1, 1);
    source.Row(0)[0] = input;
    filter.Apply(source, target);
    if (source.Row(0)[0] != input || target.Row(0)[0] != expected) {
        std::fprintf(
            stderr, "input=%08x actual=%08x expected=%08x\n", input, target.Row(0)[0], expected);
        throw std::runtime_error("Disjoint color filter");
    }
    filter.Apply(source);
    Check(source.Row(0)[0] == expected, "In-place color filter");
}

/**
 * @brief Validate channel semantics including translucent, saturated and neutral pixels.
 * @throws std::runtime_error If a channel or parameter check fails.
 */
void CheckAdjustments() {
    CheckPixel(ColorFilter::Brightness(2), 0x80402010, 0x80804020);
    CheckPixel(ColorFilter::Brightness(0), 0x80800000, 0x80000000);
    CheckPixel(ColorFilter::Contrast(0), 0x80402010, 0x80404040);
    CheckPixel(ColorFilter::Contrast(2), 0xff4080ff, 0xff0181ff);
    CheckPixel(ColorFilter::Sepia(1), 0xffff0000, 0xff645945);
    CheckPixel(ColorFilter::HueRotate(std::numbers::pi), 0xffff0000, 0xff006d6d);
    CheckPixel(ColorFilter::HueRotate(-1.25), 0x80555555, 0x80555555);
    CheckPixel(ColorFilter::Opacity(0.5), 0xffff0000, 0x80800000);
    CheckPixel(ColorFilter::Opacity(0), 0x80203341, 0);
    CheckPixel(ColorFilter::Saturation(0), 0xffff0000, 0xff363636);
    CheckPixel(ColorFilter::Grayscale(), 0xff00ff00, 0xffb6b6b6);
    CheckPixel(ColorFilter::Invert(), 0x80503010, 0x80305070);
    /*
     * Check both transparent black and the upper limit of valid premultiplied color.
     */
    for (const auto& filter :
         {ColorFilter::Brightness(1),
          ColorFilter::Contrast(1),
          ColorFilter::Sepia(0),
          ColorFilter::Opacity(1),
          ColorFilter::HueRotate(0)}) {
        CheckPixel(filter, 0, 0);
        CheckPixel(filter, 0xe2e21d11, 0xe2e21d11);
    }
    /**
     * @brief Verify rejection before a filter can change any pixel or command.
     * @details Invoke the supplied factory with a single invalid scalar argument.
     * @throws std::runtime_error If construction unexpectedly succeeds.
     */
    const auto invalid = [](auto make, double argument) {
        try {
            static_cast<void>(make(argument));
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error("Accepted invalid image effect argument");
    };
    for (const auto make :
         {ColorFilter::Brightness,
          ColorFilter::Contrast,
          ColorFilter::Sepia,
          ColorFilter::Opacity,
          ColorFilter::Saturation,
          ColorFilter::HueRotate}) {
        invalid(make, std::numeric_limits<double>::infinity());
        invalid(make, std::numeric_limits<double>::quiet_NaN());
        if (make != ColorFilter::HueRotate) {
            invalid(make, -0.01);
        }
    }
    invalid(ColorFilter::Opacity, 1.01);
    invalid(ColorFilter::Sepia, 1.01);
}

/**
 * @brief Check every valid premultiplied channel against independent rational arithmetic.
 * @details Each row selects an alpha and exercises rising, falling and constant channels.
 * @throws std::runtime_error If an opacity or gain lands on the wrong side of a byte boundary.
 */
void CheckPremultipliedLevels() {
    /*
     * Cover all 32,896 legal pairs in the lower triangle of a single image.
     * The red and green ramps complement each other. Blue equals alpha.
     */
    Image source(256, 256), filtered(256, 256);
    for (unsigned alpha = 0; alpha <= 255; ++alpha) {
        auto row = source.Row(alpha);
        for (unsigned value = 0; value <= alpha; ++value) {
            row[value] = (alpha << 24) | (value << 16) | ((alpha - value) << 8) | alpha;
        }
    }
    /*
     * Gains are measured in eighths. Opacity stops at one while brightness
     * and contrast also exercise saturation at one and a half and two.
     */
    for (unsigned gain : {0u, 1u, 3u, 4u, 5u, 6u, 7u, 8u, 12u, 16u}) {
        for (unsigned mode = 0; mode < 3; ++mode) {
            if (mode == 0 && gain > 8) {
                continue;
            }
            const double factor = gain / 8.0;
            const auto   filter = mode == 0 ? ColorFilter::Opacity(factor)
                                            : (mode == 1 ? ColorFilter::Brightness(factor)
                                                         : ColorFilter::Contrast(factor));
            filter.Apply(source, filtered);
            for (unsigned alpha = 0; alpha <= 255; ++alpha) {
                const auto row    = filtered.Row(alpha);
                const auto result = mode == 0 ? (alpha * gain + 4) / 8 : alpha;
                /**
                 * @brief Compute one channel with positive half ties rounded upward.
                 * @details The input value is premultiplied by the original row alpha.
                 */
                const auto expected = [&](unsigned value) -> unsigned {
                    if (mode == 0) {
                        return alpha ? (value * result + alpha / 2) / alpha : 0;
                    }
                    const int bias = mode == 2 ? (8 - int(gain)) * int(alpha) : 0;
                    return std::clamp((int(2 * gain * value) + bias + 8) / 16, 0, int(alpha));
                };
                for (unsigned value = 0; value <= alpha; ++value) {
                    const auto pixel = (result << 24) | (expected(value) << 16) |
                                       (expected(alpha - value) << 8) | expected(alpha);
                    Check(row[value] == pixel, "Premultiplied color rounding");
                }
            }
        }
    }
}

/**
 * @brief Verify stage order, alpha extraction, source aliasing and recorded lifetimes.
 * @throws std::runtime_error On a missing or duplicated filter application.
 */
void CheckEffectOwnership() {
    /*
     * Clamping before inversion distinguishes the intended order from a
     * fused matrix. The input image also serves as an overlapping target.
     */
    Image input(3, 1);
    input.Row(0)[0] = 0xff806040;
    const ImageSnapshot frozen(input);
    ImageEffects        plan;
    Check(plan.IsEmpty() && plan.Apply(input)->Row(0)[0] == 0xff806040, "Empty effect list");
    plan.Add(ColorFilter::Brightness(2));
    plan.Add(ColorFilter::Invert());
    Paint paint;
    paint.SetImageEffects(&plan);
    plan.Add(ColorFilter::Opacity(0));
    Check(plan.Apply(input)->Row(0)[0] == 0, "Added stage not applied");
    Canvas(input).DrawImage(input, {1, 0}, paint);
    Check(input.Row(0)[1] == 0xff003f7f && input.Row(0)[2] == 0, "Aliased filtered image");
    /*
     * Recording captures the paint and mask. Change both before playback.
     */
    CanvasRecorder recorder(3, 1);
    recorder.GetCanvas()->DrawImage(frozen, {}, paint);
    ImageEffects alpha;
    alpha.Add(ColorFilter::Opacity(0.5));
    paint.SetImageEffects(&alpha);
    paint.SetColor(0xff00ff00);
    recorder.GetCanvas()->DrawMask(frozen, {1, 0}, paint);
    recorder.GetCanvas()->DrawMask(input, {2, 0}, paint);
    paint.SetImageEffects(nullptr);
    auto   picture = recorder.Finish();
    Canvas target(input);
    target.Clear();
    picture.Replay(target);
    Check(
        input.Row(0)[0] == 0xff003f7f && input.Row(0)[1] == 0x80008000 &&
            input.Row(0)[2] == 0x80008000,
        "Recorded image and mask effects");
    target.DrawImage(frozen, {}, paint);
    Check(input.Row(0)[0] == 0xff806040, "Cleared image effect plan");
}

/**
 * @brief Compare complete mixed pipelines against separately materialized image stages.
 * @throws std::runtime_error On changed filter order, stale storage or a stride error.
 */
void CheckEffectSequences() {
    /*
     * Exercise the border and the tail of a vectorized row. A solid sentinel
     * guards the two padding words following each visible row.
     */
    constexpr int                                kWidth = 35, kHeight = 19, kStride = kWidth + 2;
    std::array<std::uint32_t, kStride * kHeight> storage;
    storage.fill(0xdeadbeef);
    PixelBuffer buffer{
        {reinterpret_cast<std::uint8_t*>(storage.data()), sizeof(storage)},
        kWidth,
        kHeight,
        kStride * 4,
        PixelFormat::ARGB32_PREMULTIPLIED
    };
    auto canvas = Canvas::ForMemory(buffer);
    canvas.Clear();
    Paint paint;
    paint.SetColor(0xb0533291);
    canvas.DrawRect(0, 1, 27, 9, paint);
    /*
     * The converted memory canvas owns its raster until explicit publication.
     */
    canvas.Flush();
    const auto  snapshot = ImageSnapshot::FromPixels(buffer);
    const auto& source   = canvas.Target();
    for (auto quality : {BlurQuality::FAST, BlurQuality::EXACT}) {
        for (auto edge : {BlurEdge::CLAMP, BlurEdge::TRANSPARENT}) {
            const GaussianBlur horizontal(2.75, 0, quality, edge);
            const GaussianBlur vertical(0, 1.5, quality, edge);
            const DropShadow   shadow({2.25, -1.5}, 1.75, 0x80402010);
            const auto         color = ColorFilter::Sepia(0.6);
            ImageEffects       chain;
            chain.Add(horizontal);
            chain.Add(color);
            chain.Add(vertical);
            chain.Add(shadow);
            chain.Add(ColorFilter::Invert());
            const auto output = chain.Apply(source);
            auto       first  = horizontal.Apply(snapshot);
            Image      tinted(kWidth, kHeight);
            color.Apply(*first, tinted);
            auto expected = shadow.Apply(*vertical.Apply(tinted));
            ColorFilter::Invert().Apply(*expected);
            Check(
                std::ranges::equal(output->Pixels(), expected->Pixels()),
                "Image effect stage order");
        }
    }
    for (int y = 0; y < kHeight; ++y) {
        Check(
            std::ranges::equal(source.Row(y), snapshot.Raster().Row(y)) &&
                storage[y * kStride + kWidth] == 0xdeadbeef &&
                storage[y * kStride + kWidth + 1] == 0xdeadbeef,
            "Filtering mutated strided input or row guards");
    }
    Image        empty(0, 0);
    ImageEffects zero;
    zero.Add(GaussianBlur(0));
    zero.Add(DropShadow({1, 1}, 0));
    Check(zero.Apply(empty)->Pixels().empty(), "Empty image effect result");
}

}

/**
 * @brief Run direct numeric, ownership and stage order checks before the random suite.
 * @throws std::runtime_error On incorrect input validation, ownership or pixels.
 */
void TestImageEffects() {
    CheckAdjustments();
    CheckPremultipliedLevels();
    CheckEffectOwnership();
    CheckEffectSequences();
}

}
