/**
 * @file smoke.cc
 * @brief Deterministic cross-product checks for Picasso Canvas and source effects.
 */

#include "../../../components/picasso/picasso.h"

#if defined(XOS_PICASSO_SKIA_ORACLE)
#include "skia-oracle.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace XOS::Picasso::Benchmark {
namespace {

/**
 * @brief Nonaligned target dimensions and a translucent background for destination-dependent modes.
 */
constexpr int           kWidth = 79, kHeight = 59;
constexpr std::uint32_t kBackground = 0x96452180;

/**
 * @brief Ordered names aligned with BlendOperator values in the public API.
 */
constexpr std::array kOperators{
    "clear",
    "source",
    "source_over",
    "source_in",
    "source_out",
    "source_atop",
    "destination",
    "destination_over",
    "destination_in",
    "destination_out",
    "destination_atop",
    "xor",
    "add",
    "saturate",
    "multiply",
    "screen",
    "overlay",
    "darken",
    "lighten",
    "color_dodge",
    "color_burn",
    "hard_light",
    "soft_light",
    "difference",
    "exclusion",
    "hsl_hue",
    "hsl_saturation",
    "hsl_color",
    "hsl_luminosity"};
static_assert(kOperators.size() == unsigned(BlendOperator::HSL_LUMINOSITY) + 1);

/**
 * @brief Stable labels for diagnostic rows. Each operation consumes the selected blend.
 */
constexpr std::array kDraws{
    "fill",
    "stroke",
    "fill-stroke",
    "gradient",
    "pattern",
    "image",
    "mask",
    "region",
    "layer",
    "image-chain"};

/**
 * @brief Centered image placement chosen to cover both background colors.
 */
constexpr Point kOrigin{19.25, 15.5};

/**
 * @brief Stops with different alpha and chroma for all interpolation modes.
 */
constexpr ColorStop kStops[] = {
    {   0, 0x80351260},
    {0.43, 0xffe69123},
    {   1, 0xc0509966}
};

/**
 * @brief Draw a curved contour with two shared endpoints and both curve degrees.
 * @return Newly constructed path crossing the interior of the test tile.
 */
Path Curve() {
    Path path;
    path.MoveTo({6.25, 19});
    path.CubicTo({19, -8}, {62, 8.5}, {68, 22.25});
    path.QuadraticTo({42, 72}, {6.25, 19});
    path.Close();
    return path;
}

/**
 * @brief Check the stack explicitly so an unclosed group cannot hide a draw.
 * @param target Canvas with one matching save.
 * @throws std::runtime_error On an unbalanced state stack.
 */
void Restore(Canvas& target) {
    if (!target.Restore()) {
        throw std::runtime_error("Smoke restore failed");
    }
}

/**
 * @brief Check every representable layer opacity against a rational reference.
 * @details A clear parent exposes the filtered premultiplied bytes directly.
 * Each row fixes alpha while green and blue sweep the legal interval in opposite directions.
 * @throws std::runtime_error If a group is unbalanced or a channel rounds incorrectly.
 */
void CheckLayerOpacity() {
    Image  source(256, 256, 0);
    Canvas target(256, 256);
    for (unsigned alpha = 0; alpha < 256; ++alpha) {
        auto row = source.Row(alpha);
        for (unsigned blue = 0; blue <= alpha; ++blue) {
            row[blue] = (alpha << 24) | (alpha << 16) | ((alpha - blue) << 8) | blue;
        }
    }
    /*
     * Reuse the attachment to catch stale parameters at gain changes. Evaluate
     * ties in integer arithmetic independently of the CPU matrix implementation.
     */
    unsigned checked = 0;
    for (unsigned gain = 0; gain <= 512; ++gain) {
        const auto filter = ColorFilter::Opacity(gain / 512.0);
        Paint      group;
        group.SetLayerColorFilter(&filter);
        target.Clear();
        target.SaveLayer(group);
        target.DrawImage(source);
        Restore(target);
        const auto pixels = target.Readback();
        for (unsigned alpha = 0; alpha < 256; ++alpha) {
            const auto row    = pixels->Row(alpha);
            const auto result = (alpha * gain + 256) / 512;
            for (unsigned blue = 0; blue <= alpha; ++blue) {
                const auto b        = alpha ? (blue * result + alpha / 2) / alpha : 0;
                const auto g        = alpha ? ((alpha - blue) * result + alpha / 2) / alpha : 0;
                const auto expected = (result << 24) | (result << 16) | (g << 8) | b;
                if (row[blue] != expected) {
                    std::fprintf(
                        stderr,
                        "gain=%u/512 alpha=%u blue=%u expected=%08x actual=%08x\n",
                        gain,
                        alpha,
                        blue,
                        expected,
                        row[blue]);
                    throw std::runtime_error("Layer opacity mismatch");
                }
                ++checked;
            }
        }
    }
    std::fprintf(stderr, "opacity_samples=%u\n", checked);
}

/**
 * @brief Exercise every source alpha, destination alpha and coverage byte on both targets.
 * @throws std::runtime_error If either backend disagrees with the rational reference.
 */
void CheckSaturate() {
    Image  source(256, 256), backdrop(256, 256), result(256, 256);
    Canvas cpu(result), device(256, 256);
    for (unsigned b = 0; b < 256; ++b) {
        auto src = source.Row(b);
        auto dst = backdrop.Row(b);
        for (unsigned a = 0; a < 256; ++a) {
            const unsigned u = (a * 19 + b * 31) % (a + 1);
            src[a]           = (a << 24) | (a << 16) | (u << 8) | (a - u);
            dst[a]           = (b << 24) | (b << 8) | (b / 2);
        }
    }
    Paint replace, paint;
    replace.SetOperator(BlendOperator::SOURCE);
    paint.SetOperator(BlendOperator::SATURATE);
    unsigned checked = 0;
    for (unsigned mask = 0; mask < 256; ++mask) {
        paint.SetOpacity(static_cast<std::uint8_t>(mask));
        for (auto* canvas : {&cpu, &device}) {
            canvas->DrawImage(backdrop, {}, replace);
            canvas->DrawImage(source, {}, paint);
        }
        const auto pixels = device.Readback();
        for (unsigned b = 0; b < 256; ++b) {
            const auto raster = std::as_const(result).Row(b);
            const auto gpu    = pixels->Row(b);
            const auto src    = std::as_const(source).Row(b);
            const auto dst    = std::as_const(backdrop).Row(b);
            for (unsigned a = 0; a < 256; ++a) {
                /*
                 * Doubling the numerator before division implements ties up
                 * independently of the rounding used by the native kernels.
                 */
                const unsigned numerator   = 2 * mask * std::min(a, 255 - b);
                const unsigned denominator = 255 * std::max(1u, a);
                auto           expected    = dst[a];
                for (unsigned shift = 0; shift < 32; shift += 8) {
                    const unsigned channel = (src[a] >> shift) & 255;
                    const unsigned delta   = ((channel * numerator / denominator) + 1) / 2;
                    expected += delta << shift;
                }
                if (raster[a] != expected || gpu[a] != expected) {
                    std::fprintf(
                        stderr,
                        "saturate src=%08x dst=%08x mask=%u expected=%08x cpu=%08x gpu=%08x\n",
                        src[a],
                        dst[a],
                        mask,
                        expected,
                        raster[a],
                        gpu[a]);
                    throw std::runtime_error("Saturate coverage mismatch");
                }
                ++checked;
            }
        }
    }
    std::fprintf(stderr, "saturate_samples=%u\n", checked);
}

/**
 * @brief Compare artistic blend quantization on a grid of every source and destination alpha.
 * @throws std::runtime_error When a device byte differs from the CPU compositor.
 */
void CheckArtisticBlends() {
    constexpr std::array kModes{
        BlendOperator::COLOR_DODGE,
        BlendOperator::COLOR_BURN,
        BlendOperator::SOFT_LIGHT,
        BlendOperator::HSL_HUE,
        BlendOperator::HSL_SATURATION,
        BlendOperator::HSL_COLOR,
        BlendOperator::HSL_LUMINOSITY};
    Image        source(256, 256), backdrop(256, 256), result(256, 256);
    Canvas       cpu(result), gpu(256, 256);
    std::mt19937 random(927134);
    /**
     * @brief Sample all legal byte values independently at the selected alpha.
     * @details Each channel is bounded by alpha to keep the pixel premultiplied.
     */
    const auto pixel = [&](unsigned alpha) {
        unsigned value = alpha << 24;
        for (unsigned shift = 0; shift < 24; shift += 8) {
            value |= unsigned(random() % (alpha + 1)) << shift;
        }
        return value;
    };
    for (unsigned y = 0; y < 256; ++y) {
        for (unsigned x = 0; x < 256; ++x) {
            source.Row(y)[x]   = pixel(x);
            backdrop.Row(y)[x] = pixel(y);
        }
    }
    Paint replace, blend;
    replace.SetOperator(BlendOperator::SOURCE);
    unsigned checked = 0, errors = 0;
    for (auto mode : kModes) {
        blend.SetOperator(mode);
        for (unsigned weight : {37u, 127u, 201u, 255u}) {
            blend.SetOpacity(static_cast<std::uint8_t>(weight));
            for (auto* canvas : {&cpu, &gpu}) {
                canvas->DrawImage(backdrop, {}, replace);
                canvas->DrawImage(source, {}, blend);
            }
            const auto actual = gpu.Readback();
            for (unsigned y = 0; y < 256; ++y) {
                for (unsigned x = 0; x < 256; ++x) {
                    const auto expected = std::as_const(result).Row(y)[x];
                    const auto value    = actual->Row(y)[x];
                    if (value != expected && ++errors <= 16) {
                        std::fprintf(
                            stderr,
                            "artistic op=%u mask=%u src=%08x dst=%08x cpu=%08x gpu=%08x\n",
                            unsigned(mode),
                            weight,
                            std::as_const(source).Row(y)[x],
                            std::as_const(backdrop).Row(y)[x],
                            expected,
                            value);
                    }
                    ++checked;
                }
            }
        }
    }
    std::fprintf(stderr, "artistic_samples=%u errors=%u\n", checked, errors);
    if (errors) {
        throw std::runtime_error("Artistic blend mismatch");
    }
}

/**
 * @brief Exercise half-byte boundaries, repeated stops and nonintegral gradient coordinates.
 * @throws std::runtime_error When the two backends choose different color bytes.
 */
void CheckGradientPrecision() {
    constexpr int       kColumns = 137, kRows = 97;
    constexpr ColorStop kSharp[]{
        {           0, 0x80401836},
        {0.5000000001, 0xff302100},
        {0.5000000001, 0xff79b530},
        {           1, 0xff432101}
    };
    constexpr ColorStop kTranslucent[]{
        {   0, 0x40221133},
        {0.43, 0xeb3b72ac},
        {   1, 0xffdb6723}
    };
    Image    pixels(kColumns, kRows);
    Canvas   cpu(pixels), gpu(kColumns, kRows);
    unsigned samples = 0, errors = 0;
    /**
     * @brief Compare the entire attachment for one set of gradient parameters.
     * @details The gradient is sampled over transparent black at every pixel center.
     */
    const auto compare = [&](const Gradient& gradient) {
        Paint paint;
        paint.SetGradient(gradient);
        for (auto* canvas : {&cpu, &gpu}) {
            canvas->Clear();
            canvas->DrawPaint(paint);
        }
        const auto actual = gpu.Readback();
        for (int y = 0; y < kRows; ++y) {
            const auto expected = std::as_const(pixels).Row(y);
            const auto row      = actual->Row(y);
            for (int x = 0; x < kColumns; ++x) {
                if (expected[x] != row[x] && ++errors <= 8) {
                    std::fprintf(
                        stderr,
                        "gradient case=%u x=%d y=%d cpu=%08x gpu=%08x\n",
                        samples / (kColumns * kRows),
                        x,
                        y,
                        expected[x],
                        row[x]);
                }
                ++samples;
            }
        }
    };
    for (auto mode : {GradientInterpolation::PREMULTIPLIED, GradientInterpolation::STRAIGHT_SRGB}) {
        for (auto edge :
             {GradientExtend::NONE,
              GradientExtend::PAD,
              GradientExtend::REPEAT,
              GradientExtend::REFLECT}) {
            auto line = Gradient::Linear({0.25, 3.75}, {32.25, 20.75}, kTranslucent, edge, mode);
            line.SetUserTransform({1, 0.125, 0, 1, 3.5, -1});
            compare(line);
            compare(
                Gradient::Radial({6.75, 27.75}, 0, {9.75, 27.75}, 24, kTranslucent, edge, mode));
            compare(Gradient::Linear({0, 0}, {65, 0}, kSharp, edge, mode));
        }
    }
    compare(Gradient::Conic({63.75, 46}, 0.2, kTranslucent));
    compare(Gradient::Conic({48.25, 53.75}, 0.2, kTranslucent));
    compare(Gradient::Radial({38.5, 8.5}, 0, {41.5, 8.5}, 24, kTranslucent, GradientExtend::NONE));
    compare(
        Gradient::Radial({-2.5, 69.5}, 0, {0.5, 69.5}, 24, kTranslucent, GradientExtend::REPEAT));
    std::fprintf(stderr, "gradient_samples=%u errors=%u\n", samples, errors);
    if (errors) {
        throw std::runtime_error("Gradient precision mismatch");
    }
}

/**
 * @brief Compare contrast filtering before any spatial pass can conceal rounding differences.
 * @throws std::runtime_error When the color transform changes a premultiplied byte.
 */
void CheckContrastPrecision() {
    Image  source(256, 256), expected(256, 256);
    Canvas cpu(expected), gpu(256, 256);
    for (unsigned alpha = 0; alpha < 256; ++alpha) {
        auto row = source.Row(alpha);
        for (unsigned value = 0; value <= alpha; ++value) {
            row[value] = (alpha << 24) | (value * 0x010101u);
        }
    }
    unsigned errors = 0, checked = 0;
    for (double gain : {0.3, 0.7, 1.25, 1.4}) {
        ImageEffects effects;
        effects.Add(ColorFilter::Contrast(gain));
        Paint paint;
        paint.SetImageEffects(&effects);
        for (auto* canvas : {&cpu, &gpu}) {
            canvas->Clear();
            canvas->DrawImage(source, {}, paint);
        }
        const auto result = gpu.Readback();
        for (unsigned alpha = 0; alpha < 256; ++alpha) {
            const auto row    = std::as_const(expected).Row(alpha);
            const auto actual = result->Row(alpha);
            for (unsigned value = 0; value <= alpha; ++value) {
                if (row[value] != actual[value] && ++errors <= 16) {
                    std::fprintf(
                        stderr,
                        "contrast gain=%.2f a=%u v=%u cpu=%08x gpu=%08x\n",
                        gain,
                        alpha,
                        value,
                        row[value],
                        actual[value]);
                }
                ++checked;
            }
        }
    }
    std::fprintf(stderr, "contrast_samples=%u errors=%u\n", checked, errors);
    if (errors) {
        throw std::runtime_error("Contrast precision mismatch");
    }
}

/**
 * @brief Check tap selection at half-texel offsets and near cancelling translations.
 * @param tile Nonuniform premultiplied texels shared by both backends.
 * @throws std::runtime_error If a device tap changes any interpolated channel.
 */
void CheckPatternPrecision(const Image& tile) {
    constexpr int    kColumns = 137, kRows = 97;
    constexpr Affine kPlacements[]{
        { 1.25, 0,  0.0625, 1, 0.25,  9.25},
        { 1.25, 0,  0.0625, 1,  5.5, 68.75},
        {-1.25, 0, -0.0625, 1, 88.5,  52.5},
        {-1.25, 0, -0.0625, 1,   87,    49}
    };
    Image  pixels(kColumns, kRows);
    Canvas cpu(pixels), gpu(kColumns, kRows);
    Paint  paint;
    paint.SetOperator(BlendOperator::SOURCE);
    unsigned samples = 0;
    for (const auto& placement : kPlacements) {
        for (auto edge :
             {ImageExtend::NONE, ImageExtend::PAD, ImageExtend::REPEAT, ImageExtend::REFLECT}) {
            paint.SetImagePattern(tile, edge, placement);
            for (auto filter : {ImageFilter::NEAREST, ImageFilter::BILINEAR}) {
                paint.SetImageFilter(filter);
                cpu.DrawPaint(paint);
                gpu.DrawPaint(paint);
                const auto actual = gpu.Readback();
                for (int y = 0; y < kRows; ++y) {
                    const auto expected = std::as_const(pixels).Row(y);
                    const auto row      = actual->Row(y);
                    for (int x = 0; x < kColumns; ++x) {
                        if (expected[x] != row[x]) {
                            std::fprintf(
                                stderr,
                                "pattern case=%u x=%d y=%d cpu=%08x gpu=%08x\n",
                                samples / (kColumns * kRows),
                                x,
                                y,
                                expected[x],
                                row[x]);
                            throw std::runtime_error("Pattern tap mismatch");
                        }
                        ++samples;
                    }
                }
            }
        }
    }
    std::fprintf(stderr, "pattern_samples=%u\n", samples);
}

/**
 * @brief Reuse CPU and device attachments across the entire capability matrix.
 * @details Each comparison begins with identical translucent pixels. Only a completed
 * readback meeting all pixel and state checks contributes a passing row.
 */
class Smoke {
public:

    /**
     * @brief Initialize a nonuniform image, including transparent and opaque texels.
     * @param limit Maximum allowed absolute channel difference.
     * @throws std::runtime_error If no device is available.
     */
    explicit Smoke(unsigned limit) : limit_(limit) {
        if (!device_.GetBackend()) {
            throw std::runtime_error("Missing device backend");
        }
#if defined(XOS_PICASSO_SKIA_ORACLE)
        if (device_.GetBackend() != Xpu::Backend::METAL) {
            throw std::runtime_error("Expected a Metal canvas for the Skia comparison");
        }
#endif
        for (int y = 0; y < tile_.Height(); ++y) {
            auto row = tile_.Row(y);
            for (int x = 0; x < tile_.Width(); ++x) {
                const unsigned a = (x * 31 + y * 23) & 255;
                row[x] = (a << 24) | ((a * x / 32) << 16) | ((a * y / 24) << 8) | (a * 3 / 4);
            }
        }
    }

    /**
     * @brief Compare blending, filtering, analytic coverage and isolated groups.
     * @return Process status for the complete matrix.
     * @throws std::runtime_error If a device operation fails before a comparison.
     */
    int Run() {
#if defined(XOS_PICASSO_SKIA_ORACLE)
        std::puts(
            "family,variant,operation,mode,backend,different,over_limit,peak,x,y,picasso,skia,"
            "picasso_changed,skia_changed,limit,result,reference_conflicts,compatible_errors");
#else
        std::puts("family,variant,operation,mode,changed,peak,result");
#endif
        /*
         * Exercise the host spelling before the first submission and the
         * device spelling between matrices. Both must preserve the canvas.
         */
        device_.resetStatus();
        Blends();
        device_.ResetStatus();
        Geometry();
        Sources();
        Effects();
        device_.Wait();
        if (limit_ == 0) {
            CheckLayerOpacity();
            CheckSaturate();
            CheckArtisticBlends();
            CheckGradientPrecision();
            CheckPatternPrecision(tile_);
            CheckContrastPrecision();
        }
        std::fprintf(
            stderr,
            "checks=%u failed=%u peak=%u limit=%u backend=%u\n",
            checks_,
            failed_,
            peak_,
            limit_,
            unsigned(*device_.GetBackend()));
#if defined(XOS_PICASSO_SKIA_ORACLE)
        if (!oracle_.Complete()) {
            return 1;
        }
#endif
        return failed_ ? 1 : 0;
    }

private:

    /**
     * @brief Draw the software control and submitted case independently.
     * @param family Feature group.
     * @param variant Tested parameter or operation.
     * @param operation Drawing entry point.
     * @param mode Additional zero-based variation.
     * @param draw Receives the destination and whether it is the control.
     * @param preserve Expect an unchanged destination for the destination operator.
     * @throws std::runtime_error On a failed submission, readback or state invariant.
     */
    void Compare(
        const char* family,
        const char* variant,
        const char* operation,
        unsigned    mode,
        const auto& draw,
        bool        preserve = false) {
        /*
         * Preserve caches across draws but reset the attachment contents. A
         * second color inside the draw area makes backdrop filtering observable.
         */
        for (auto* canvas : {&cpu_, &device_}) {
            canvas->Clear(kBackground);
            Paint accent;
            accent.SetColor(0x80502a27);
            canvas->DrawRect(28, 11, 9, 35, accent);
        }
        const ImageSnapshot base(cpu_.Target(), 0);
#if defined(XOS_PICASSO_SKIA_ORACLE)
        /*
         * Exercise the actual CPU paint chain against the independent Skia image.
         * The ordinary parity test keeps its separately materialized control.
         */
        draw(cpu_, false);
#else
        draw(cpu_, true);
#endif
        draw(device_, false);
        if (cpu_.HasClip() || device_.HasClip() || !cpu_.GetTransform().IsIdentity() ||
            !device_.GetTransform().IsIdentity() || cpu_.Restore() || device_.Restore()) {
            throw std::runtime_error("Smoke state escaped its draw");
        }
        const auto image   = device_.Readback();
        unsigned   changed = 0, peak = 0;
        for (int y = 0; y < kHeight; ++y) {
            const auto expected = reference_.Row(y);
            const auto actual   = image->Row(y);
            const auto before   = base.Raster().Row(y);
            for (int x = 0; x < kWidth; ++x) {
                changed += expected[x] != before[x];
                if (expected[x] == actual[x]) {
                    continue;
                }
                if (!peak && !limit_) {
                    std::fprintf(
                        stderr,
                        "%s/%s/%s mode=%u first=(%d,%d) cpu=%08x device=%08x\n",
                        family,
                        variant,
                        operation,
                        mode,
                        x,
                        y,
                        expected[x],
                        actual[x]);
                }
                for (unsigned shift = 0; shift < 32; shift += 8) {
                    const int a = (expected[x] >> shift) & 255, b = (actual[x] >> shift) & 255;
                    peak = std::max(peak, unsigned(std::abs(a - b)));
                }
            }
        }
        /*
         * Two identical blank outputs must not count as exercised drawing.
         */
        const bool pass = peak <= limit_ && (preserve ? changed == 0 : changed != 0);
        ++checks_;
        failed_ += !pass;
        peak_ = std::max(peak_, peak);
#if defined(XOS_PICASSO_SKIA_ORACLE)
        oracle_.Compare(
            {family, variant, operation, mode}, tile_, base.Raster(), reference_, *image, limit_);
#else
        std::printf(
            "%s,%s,%s,%u,%u,%u,%s\n",
            family,
            variant,
            operation,
            mode,
            changed,
            peak,
            pass ? "pass" : "fail");
#endif
    }

    /**
     * @brief Apply every operator to each source family with binary and gray coverage.
     * @throws std::runtime_error On a failed draw or group restore.
     */
    void Blends() {
        const Path      path         = Curve();
        const PixelRect rectangles[] = {
            { 8,  9, 49, 37},
            {35, 25, 60, 49}
        };
        const Region region(rectangles);
        ImageEffects chain;
        chain.Add(GaussianBlur(1.5, 2));
        chain.Add(ColorFilter::Sepia(.65));
        chain.Add(ColorFilter::Opacity(.75));
        for (unsigned op = 0; op < kOperators.size(); ++op) {
            for (unsigned aa = 0; aa < 2; ++aa) {
                for (unsigned kind = 0; kind < kDraws.size(); ++kind) {
                    Paint paint;
                    paint.SetColor(0xc0a1532d);
                    paint.SetOpacity(179);
                    paint.SetOperator(static_cast<BlendOperator>(op));
                    paint.SetAntialias(aa != 0);
                    if (kind == 1 || kind == 2) {
                        paint.SetStyle(
                            kind == 1 ? PaintStyle::STROKE : PaintStyle::FILL_AND_STROKE);
                        paint.SetStrokeWidth(2.75);
                    } else if (kind == 3) {
                        paint.SetGradient(Gradient::Radial({31, 20}, 2, {32, 21}, 31, kStops));
                    } else if (kind == 4) {
                        paint.SetImagePattern(
                            tile_, ImageExtend::REFLECT, {1, .25, .125, 1, 1, -2});
                    } else if (kind == 9) {
                        paint.SetImageEffects(&chain);
                    }
                    Compare(
                        "blend",
                        kOperators[op],
                        kDraws[kind],
                        aa,
                        [&](Canvas& target, bool) {
                            target.Save();
                            Path clip;
                            clip.AddRectangle({5.5, 6.75}, 64.5, 44);
                            target.Clip(clip, paint);
                            switch (kind) {
                            case 5:
                            case 9: target.DrawImage(tile_, kOrigin, paint); break;
                            case 6: target.DrawMask(tile_, kOrigin, paint); break;
                            case 7: target.DrawRegion(region, paint); break;
                            case 8:
                                target.SaveLayer({13, 9, 46, 38}, paint);
                                target.DrawImage(tile_, kOrigin);
                                Restore(target);
                                break;
                            default: target.Draw(path, paint); break;
                            }
                            Restore(target);
                        },
                        op == unsigned(BlendOperator::DESTINATION));
                }
            }
        }
    }

    /**
     * @brief Cross both winding rules and AA modes with every Boolean and stroke style.
     * @throws std::runtime_error On a failed operation or draw.
     */
    void Geometry() {
        constexpr std::array kOps{
            "union", "intersection", "difference", "xor", "reverse_difference"};
        constexpr std::array kCaps{"butt", "round", "square"};
        constexpr std::array kJoins{"miter", "round", "bevel"};
        const Path           curve = Curve();
        Path                 rect;
        rect.AddRectangle({24, 15.25}, 39.75, 36);
        for (unsigned variant = 0; variant < 4; ++variant) {
            const auto rule = variant & 2 ? FillRule::EVEN_ODD : FillRule::WINDING;
            Paint      paint;
            paint.SetColor(0xc053629a);
            paint.SetAntialias(bool(variant & 1));
            for (unsigned i = 0; i < kOps.size(); ++i) {
                const auto op     = static_cast<PathOperation>(i);
                const auto result = curve.Combine(rect, op, rule, rule);
                Compare("boolean", kOps[i], "path", variant, [&](Canvas& canvas, bool) {
                    canvas.Draw(result, paint);
                });
                const Region clip({0, 0, kWidth, kHeight});
                const auto   regions =
                    curve.ToRegion(clip, rule).Combine(rect.ToRegion(clip, rule), op);
                Compare("boolean", kOps[i], "region", variant, [&](Canvas& canvas, bool) {
                    canvas.DrawRegion(regions, paint);
                });
            }
            for (unsigned cap = 0; cap < 3; ++cap) {
                for (unsigned join = 0; join < 3; ++join) {
                    constexpr std::array kDash{3.5, 1.75, 2.25, 1.5};
                    StrokeStyle          style;
                    style.cap_   = static_cast<LineCap>(cap);
                    style.join_  = static_cast<LineJoin>(join);
                    style.width_ = 2.5;
                    if (variant & 2) {
                        style.dashes_      = kDash;
                        style.dash_offset_ = -1.25;
                    }
                    paint.SetStyle(PaintStyle::STROKE);
                    paint.SetStrokeStyle(style);
                    Path line;
                    line.MoveTo({8.5, 11.5});
                    line.LineTo({31, 44});
                    line.LineTo({42, 7});
                    line.LineTo({68, 38});
                    Compare("pen", kCaps[cap], kJoins[join], variant, [&](Canvas& canvas, bool) {
                        canvas.Draw(line, paint);
                    });
                }
            }
        }
    }

    /**
     * @brief Sweep patterned paints, transformed gradients and sampling modes.
     * @throws std::runtime_error On a failed submission.
     */
    void Sources() {
        constexpr std::array kExtend{"none", "pad", "repeat", "reflect"};
        constexpr std::array kSources{"linear", "radial", "pattern"};
        for (unsigned i = 0; i < kExtend.size(); ++i) {
            const auto extend = static_cast<GradientExtend>(i);
            for (unsigned mode = 0; mode < 2; ++mode) {
                const auto interpolation = static_cast<GradientInterpolation>(mode);
                for (unsigned kind = 0; kind < kSources.size(); ++kind) {
                    Paint paint;
                    if (kind == 2) {
                        paint.SetImageFilter(static_cast<ImageFilter>(mode));
                        paint.SetImagePattern(
                            tile_, static_cast<ImageExtend>(i), {.8, .1, -.1, .8, 6, 5});
                    } else {
                        auto gradient =
                            kind == 0
                                ? Gradient::Linear({7, 5}, {25, 15}, kStops, extend, interpolation)
                                : Gradient::Radial(
                                      {27, 21}, 2, {29, 18}, 16, kStops, extend, interpolation);
                        gradient.SetUserTransform({.75, 0, .125, 1, 2, 1});
                        paint.SetGradient(gradient);
                    }
                    Compare("source", kExtend[i], kSources[kind], mode, [&](Canvas& canvas, bool) {
                        canvas.DrawPaint(paint);
                    });
                }
            }
        }
        Paint angular;
        angular.SetGradient(Gradient::Conic({25, 26}, .12, kStops));
        Compare(
            "source", "wrap", "conic", 0, [&](Canvas& canvas, bool) { canvas.DrawPaint(angular); });
    }

    /**
     * @brief Compare an image effect command with a prefiltered control across all entry points.
     * @param name Unique effect label.
     * @param plan Source operations copied into the recorded paint.
     * @throws std::runtime_error On an invalid picture or failed restore.
     */
    void CompareEffect(const char* name, const ImageEffects& plan) {
        constexpr std::array kUses{
            "image", "snapshot", "mask", "snapshot-mask", "picture", "group"};
#if !defined(XOS_PICASSO_SKIA_ORACLE)
        const auto filtered = plan.Apply(tile_);
#endif
        for (unsigned sample = 0; sample < 2; ++sample) {
            for (unsigned kind = 0; kind < kUses.size(); ++kind) {
                Compare("image", name, kUses[kind], sample, [&](Canvas& canvas, bool control) {
#if defined(XOS_PICASSO_SKIA_ORACLE)
                    const Image& image = tile_;
#else
                    const Image& image = control ? *filtered : tile_;
#endif
                    Paint paint;
                    paint.SetImageFilter(static_cast<ImageFilter>(sample));
                    paint.SetColor(0xad1283a5);
                    if (!control) {
                        paint.SetImageEffects(&plan);
                    }
                    canvas.Save();
                    canvas.Concat({1, .1875, -.125, 1, 4, -1});
                    canvas.Clip(Curve());
                    if (kind == 0) {
                        canvas.DrawImage(image, kOrigin, paint);
                    } else if (kind == 1) {
                        canvas.DrawImage(ImageSnapshot(image), kOrigin, paint);
                    } else if (kind == 2) {
                        canvas.DrawMask(image, kOrigin, paint);
                    } else if (kind == 3) {
                        canvas.DrawMask(ImageSnapshot(image), kOrigin, paint);
                    } else if (kind == 4) {
                        CanvasRecorder recorder(kWidth, kHeight);
                        recorder.GetCanvas()->DrawImage(ImageSnapshot(image), kOrigin, paint);
                        recorder.GetCanvas()->DrawMask(image, {21, 17}, paint);
                        recorder.Finish().Replay(canvas);
                    } else {
                        Paint              group;
                        const GaussianBlur backdrop(2.5, BlurQuality::FAST, BlurEdge::CLAMP);
                        group.SetBackgroundBlur(&backdrop);
                        group.SetOpacity(196);
                        canvas.SaveLayer({6, 5, 58, 43}, group);
                        canvas.DrawImage(image, kOrigin, paint);
                        Restore(canvas);
                    }
                    Restore(canvas);
                });
            }
        }
    }

    /**
     * @brief Exercise specialized and matrix colors, both blur algorithms and effect ordering.
     * @throws std::runtime_error On an invalid composition.
     */
    void Effects() {
        constexpr std::array kColors{
            "gray",
            "invert",
            "saturate",
            "brightness",
            "contrast",
            "sepia",
            "hue",
            "opacity",
            "matrix",
            "remap",
            "identity"};
        const std::array colors{
            ColorFilter::Grayscale(),
            ColorFilter::Invert(),
            ColorFilter::Saturation(1.625),
            ColorFilter::Brightness(1.5),
            ColorFilter::Contrast(2),
            ColorFilter::Sepia(.75),
            ColorFilter::HueRotate(-.75),
            ColorFilter::Opacity(.625),
            ColorFilter({0, 1, 0, 0, .1, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, .25, 0, 0, .5, 0}),
            ColorFilter({0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0}),
            ColorFilter::Saturation(1)};
        static_assert(kColors.size() == colors.size());
        for (unsigned i = 0; i < colors.size(); ++i) {
            ImageEffects plan;
            plan.Add(colors[i]);
            CompareEffect(kColors[i], plan);
            for (unsigned mode = 0; mode < 4; ++mode) {
                Compare("layer", kColors[i], "color", mode, [&](Canvas& canvas, bool) {
                    const GaussianBlur kernel(2.25, 3.25);
                    Paint              group;
                    group.SetLayerColorFilter(&colors[i]);
                    group.SetContentBlur(mode & 1 ? &kernel : nullptr);
                    group.SetBackgroundBlur(mode & 2 ? &kernel : nullptr);
                    group.SetOpacity(171);
                    canvas.SaveLayer({12.25, 8.5, 50, 37.5}, group);
                    canvas.DrawImage(tile_, kOrigin);
                    Restore(canvas);
                });
            }
        }
        constexpr std::array kAxes{"horizontal", "vertical", "both"};
        for (unsigned mode = 0; mode < 4; ++mode) {
            for (unsigned axis = 0; axis < 3; ++axis) {
                const auto         quality = mode & 1 ? BlurQuality::EXACT : BlurQuality::FAST;
                const auto         edge    = mode & 2 ? BlurEdge::CLAMP : BlurEdge::TRANSPARENT;
                const GaussianBlur blur(axis == 1 ? 0 : 3.25, axis == 0 ? 0 : 1.75, quality, edge);
                ImageEffects       plan;
                plan.Add(blur);
                const auto label = std::string(kAxes[axis]) + (mode & 1 ? "-exact" : "-fast") +
                                   (mode & 2 ? "-clamp" : "-transparent");
                CompareEffect(label.c_str(), plan);
            }
        }
        const DropShadow shadow({1.5, -2.75}, 2, 0x85331c2e);
        ImageEffects     plan;
        plan.Add(shadow);
        CompareEffect("shadow", plan);
        plan.Add(ColorFilter::HueRotate(1.2));
        plan.Add(GaussianBlur(1, 3.5));
        plan.Add(ColorFilter::Contrast(.75));
        CompareEffect("cascade", plan);
    }

    /**
     * @brief Maximum channel error and accumulated per-case outcomes.
     */
    unsigned limit_, checks_ = 0, failed_ = 0, peak_ = 0;

    /**
     * @brief Control target and varying source pixels in native premultiplied order.
     */
    Image reference_{kWidth, kHeight}, tile_{33, 25};

    /**
     * @brief Canvas lifetimes are bounded by the input and control storage above.
     */
    Canvas cpu_{reference_}, device_{kWidth, kHeight};

#if defined(XOS_PICASSO_SKIA_ORACLE)
    /**
     * @brief Independent raster and Graphite targets used only by the reference executable.
     */
    SkiaOracle oracle_{kWidth, kHeight};
#endif
};

}
}

/**
 * @brief Emit one CSV result for every required parameter tuple.
 * @param argc Argument count including the executable.
 * @param argv Optional --exact to require identical output bytes.
 * @return Zero on success, one on a mismatch or two on an exception.
 */
int main(int argc, char** argv) {
    try {
        if (argc > 2 || (argc == 2 && std::string_view(argv[1]) != "--exact")) {
            throw std::invalid_argument("Expected --exact or no arguments");
        }
        XOS::Picasso::Benchmark::Smoke suite(argc == 2 ? 0 : 1);
        return suite.Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Smoke failure: %s\n", error.what());
        return 2;
    }
}
