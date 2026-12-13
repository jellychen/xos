/**
 * @file skia-scenes.cc
 * @brief Independent Skia m144 rendering of the deterministic Picasso smoke recipes.
 */

#include "skia-scenes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string_view>

#include <include/core/SkCanvas.h>
#include <include/core/SkColorFilter.h>
#include <include/core/SkImage.h>
#include <include/core/SkPathBuilder.h>
#include <include/core/SkPictureRecorder.h>
#include <include/core/SkRegion.h>
#include <include/core/SkShader.h>
#include <include/core/SkSurface.h>
#include <include/effects/SkDashPathEffect.h>
#include <include/effects/SkGradientShader.h>
#include <include/effects/SkImageFilters.h>
#include <include/effects/SkRuntimeEffect.h>
#include <include/pathops/SkPathOps.h>

namespace XOS::Picasso::Benchmark {
namespace {

using Matrix = std::array<float, 20>;

/**
 * @brief Check creation of a required reference resource or operation.
 * @param valid True for a successfully constructed recipe.
 * @throws std::runtime_error On invalid inputs or missing reference support.
 */
void Check(bool valid) {
    if (!valid) {
        throw std::runtime_error("Unrecognized or unavailable Skia recipe");
    }
}

/**
 * @brief Convert packed premultiplied fixture colors to straight Skia input.
 * @param word ARGB value in the original fixture.
 * @return Straight RGBA retaining fractional channel values.
 */
SkColor4f Straight(unsigned word) {
    const auto alpha = float(word >> 24);
    if (!alpha) {
        return {0, 0, 0, 0};
    }
    return {
        float((word >> 16) & 255) / alpha,
        float((word >> 8) & 255) / alpha,
        float(word & 255) / alpha,
        alpha / 255};
}

/**
 * @brief Construct the fixture path directly from its original control points.
 * @param rule Skia winding rule for both operands.
 * @return Closed cubic and quadratic contour.
 */
SkPath Curve(SkPathFillType rule = SkPathFillType::kWinding) {
    SkPathBuilder path;
    path.setFillType(rule);
    path.moveTo(6.25f, 19).cubicTo(19, -8, 62, 8.5f, 68, 22.25f).quadTo(42, 72, 6.25f, 19).close();
    return path.detach();
}

/**
 * @brief Select a standard Skia blend or a SkSL reference for Porter-Duff saturate.
 * @param paint Destination for the selected blender.
 * @param name Operator key, independent of the two libraries' enum ordinals.
 */
void Blend(SkPaint& paint, std::string_view name) {
    using B = SkBlendMode;
    static constexpr std::pair<std::string_view, B> kModes[]{
        {           "clear",      B::kClear},
        {          "source",        B::kSrc},
        {     "source_over",    B::kSrcOver},
        {       "source_in",      B::kSrcIn},
        {      "source_out",     B::kSrcOut},
        {     "source_atop",    B::kSrcATop},
        {     "destination",        B::kDst},
        {"destination_over",    B::kDstOver},
        {  "destination_in",      B::kDstIn},
        { "destination_out",     B::kDstOut},
        {"destination_atop",    B::kDstATop},
        {             "xor",        B::kXor},
        {             "add",       B::kPlus},
        {        "multiply",   B::kMultiply},
        {          "screen",     B::kScreen},
        {         "overlay",    B::kOverlay},
        {          "darken",     B::kDarken},
        {         "lighten",    B::kLighten},
        {     "color_dodge", B::kColorDodge},
        {      "color_burn",  B::kColorBurn},
        {      "hard_light",  B::kHardLight},
        {      "soft_light",  B::kSoftLight},
        {      "difference", B::kDifference},
        {       "exclusion",  B::kExclusion},
        {         "hsl_hue",        B::kHue},
        {  "hsl_saturation", B::kSaturation},
        {       "hsl_color",      B::kColor},
        {  "hsl_luminosity", B::kLuminosity}
    };
    for (auto [key, mode] : kModes) {
        if (key == name) {
            paint.setBlendMode(mode);
            return;
        }
    }
    Check(name == "saturate");
    static const auto effect = SkRuntimeEffect::MakeForBlender(SkString(
        "half4 main(half4 s, half4 d) { return d+s*min(1.0,(1.0-d.a)/max(s.a,0.00001)); }"));
    Check(bool(effect.effect));
    auto blender = effect.effect->makeBlender(nullptr);
    Check(bool(blender));
    paint.setBlender(std::move(blender));
}

/**
 * @brief Translate extension names without relying on enum ordering.
 * @param name Extension key.
 * @return Skia sampling policy.
 */
SkTileMode Extend(std::string_view name) {
    if (name == "none") {
        return SkTileMode::kDecal;
    }
    if (name == "pad") {
        return SkTileMode::kClamp;
    }
    if (name == "repeat") {
        return SkTileMode::kRepeat;
    }
    Check(name == "reflect");
    return SkTileMode::kMirror;
}

/**
 * @brief Construct a device gradient or transformed bitmap shader.
 * @param scene Source variant and interpolation mode.
 * @param tile Original source bitmap.
 * @return Native Skia shader.
 */
sk_sp<SkShader> Source(const SkiaScene& scene, const SkImage& tile) {
    const bool blend = scene.family_ == "blend";
    const bool conic = scene.operation_ == "conic";
    const auto extend =
        blend   ? (scene.operation_ == "pattern" ? SkTileMode::kMirror : SkTileMode::kClamp)
        : conic ? SkTileMode::kRepeat
                : Extend(scene.variant_);
    if (scene.operation_ == "pattern") {
        const auto matrix = blend ? SkMatrix::MakeAll(1, .125f, 1, .25f, 1, -2, 0, 0, 1)
                                  : SkMatrix::MakeAll(.8f, -.1f, 6, .1f, .8f, 5, 0, 0, 1);
        return tile.makeShader(
            extend,
            extend,
            SkSamplingOptions(
                blend || scene.mode_ ? SkFilterMode::kLinear : SkFilterMode::kNearest),
            &matrix);
    }
    static constexpr unsigned kColors[]    = {0x80351260, 0xffe69123, 0xc0509966};
    static constexpr float    kPositions[] = {0, .43f, 1};
    const bool                premul       = blend || conic || !scene.mode_;
    SkColor4f                 colors[3];
    for (unsigned i = 0; i < 3; ++i) {
        colors[i] = premul ? Straight(kColors[i]) : SkColor4f::FromColor(kColors[i]);
    }
    const auto     matrix = SkMatrix::MakeAll(.75f, .125f, 2, 0, 1, 1, 0, 0, 1);
    const unsigned flags  = premul ? SkGradientShader::kInterpolateColorsInPremul_Flag : 0;
    if (conic) {
        const auto rotation = SkMatrix::RotateDeg(0.12f * 180 / 3.14159265f, {25, 26});
        return SkGradientShader::MakeSweep(
            25, 26, colors, nullptr, kPositions, 3, extend, 0, 360, flags, &rotation);
    }
    if (scene.operation_ == "linear") {
        const SkPoint axis[] = {
            { 7,  5},
            {25, 15}
        };
        return SkGradientShader::MakeLinear(
            axis, colors, nullptr, kPositions, 3, extend, flags, &matrix);
    }
    Check(scene.operation_ == "radial" || scene.operation_ == "gradient");
    return SkGradientShader::MakeTwoPointConical(
        blend ? SkPoint{31, 20} : SkPoint{27, 21},
        2,
        blend ? SkPoint{32, 21} : SkPoint{29, 18},
        blend ? 31 : 16,
        colors,
        nullptr,
        kPositions,
        3,
        extend,
        flags,
        blend ? nullptr : &matrix);
}

/**
 * @brief Derive a straight RGBA transform from the documented filter parameters.
 * @param name Fixture color operation.
 * @param sequence Select the strength used by a multi-stage image recipe.
 * @return Four five-element rows for SkColorFilters.
 */
Matrix Color(std::string_view name, bool sequence = false) {
    Matrix m{1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0};
    if (name == "identity") {
        return m;
    }
    if (name == "matrix") {
        return {0, 1, 0, 0, .1f, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, .25f, 0, 0, .5f, 0};
    }
    if (name == "remap") {
        return {0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0};
    }
    if (name == "opacity") {
        m[18] = sequence ? .75f : .625f;
        return m;
    }
    if (name == "hue") {
        const float angle = sequence ? 1.2f : -.75f, c = std::cos(angle), s = std::sin(angle);
        return {
            .213f + .787f * c - .213f * s,
            .715f * (1 - c - s),
            .072f * (1 - c) + .928f * s,
            0,
            0,
            .213f * (1 - c) + .143f * s,
            .715f + .285f * c + .140f * s,
            .072f * (1 - c) - .283f * s,
            0,
            0,
            .213f * (1 - c) - .787f * s,
            .715f * (1 - c + s),
            .072f + .928f * c + .072f * s,
            0,
            0,
            0,
            0,
            0,
            1,
            0};
    }
    if (name == "gray" || name == "saturate" || name == "sepia") {
        const float     amount   = name == "sepia"  ? (sequence ? .65f : .75f)
                                   : name == "gray" ? 1.f
                                                    : -.625f;
        constexpr float kSepia[] = {.393f, .769f, .189f, .349f, .686f, .168f, .272f, .534f, .131f};
        constexpr float kLuma[]  = {54.f / 256, 183.f / 256, 19.f / 256};
        for (int y = 0; y < 3; ++y) {
            for (int x = 0; x < 3; ++x) {
                m[y * 5 + x] = (x == y ? 1 - amount : 0) +
                               amount * (name == "sepia" ? kSepia[3 * y + x] : kLuma[x]);
            }
        }
        return m;
    }
    Check(name == "brightness" || name == "contrast" || name == "invert");
    const float gain = name == "brightness" ? 1.5f
                       : name == "invert"   ? -1.f
                       : sequence           ? .75f
                                            : 2.f;
    for (unsigned i = 0; i < 3; ++i) {
        m[6 * i]     = gain;
        m[5 * i + 4] = name == "brightness" ? 0.f : (1 - gain) * .5f;
    }
    return m;
}

/**
 * @brief Evaluate one image stage at its untransformed source resolution.
 * @param parent Selects raster or Graphite storage.
 * @param input Unmodified source for this pass.
 * @param filter Optional spatial kernel.
 * @param color Optional straight-color transform.
 * @return A snapshot enforcing clipping and byte quantization between stages.
 */
sk_sp<SkImage> Stage(
    SkSurface&           parent,
    const SkImage&       input,
    sk_sp<SkImageFilter> filter,
    sk_sp<SkColorFilter> color = nullptr) {
    auto layer = parent.makeSurface(input.width(), input.height());
    Check(bool(layer));
    SkPaint paint;
    paint.setImageFilter(std::move(filter));
    paint.setColorFilter(std::move(color));
    auto* canvas = layer->getCanvas();
    canvas->clear(SK_ColorTRANSPARENT);
    canvas->drawImage(&input, 0, 0, SkSamplingOptions(), &paint);
    auto result = layer->makeImageSnapshot();
    Check(bool(result));
    return result;
}

/**
 * @brief Resolve effect order with Skia filters only.
 * @param parent Matching output backend.
 * @param tile Immutable unfiltered bitmap.
 * @param name Effect sequence label.
 * @return Premultiplied filtered source before placement and masking.
 */
sk_sp<SkImage> Filter(SkSurface& parent, const SkImage& tile, std::string_view name) {
    if (name == "image-chain") {
        auto a = Stage(parent, tile, SkImageFilters::Blur(1.5f, 2, SkTileMode::kDecal, nullptr));
        auto b = Stage(parent, *a, nullptr, SkColorFilters::Matrix(Color("sepia", true).data()));
        return Stage(parent, *b, nullptr, SkColorFilters::Matrix(Color("opacity", true).data()));
    }
    if (name == "shadow" || name == "cascade") {
        auto a = Stage(
            parent,
            tile,
            SkImageFilters::DropShadow(1.5f, -2.75f, 2, 2, Straight(0x85331c2e), nullptr, nullptr));
        if (name == "shadow") {
            return a;
        }
        auto b = Stage(parent, *a, nullptr, SkColorFilters::Matrix(Color("hue", true).data()));
        auto c = Stage(parent, *b, SkImageFilters::Blur(1, 3.5f, SkTileMode::kDecal, nullptr));
        return Stage(parent, *c, nullptr, SkColorFilters::Matrix(Color("contrast", true).data()));
    }
    if (name.starts_with("horizontal-") || name.starts_with("vertical-") ||
        name.starts_with("both-")) {
        float      x    = name.starts_with("vertical-") ? 0.f : 3.25f;
        float      y    = name.starts_with("horizontal-") ? 0.f : 1.75f;
        const auto edge = name.ends_with("-clamp") ? SkTileMode::kClamp : SkTileMode::kDecal;
        Check(name.ends_with("-clamp") || name.ends_with("-transparent"));
        return Stage(parent, tile, SkImageFilters::Blur(x, y, edge, nullptr));
    }
    return Stage(parent, tile, nullptr, SkColorFilters::Matrix(Color(name).data()));
}

/**
 * @brief Apply sampled alpha to the current paint through an independent shader clip.
 * @param canvas Active Skia canvas.
 * @param image Mask with the original alpha bytes.
 * @param sampling Nearest or bilinear reconstruction.
 * @param x User-space mask origin in columns.
 * @param y User-space mask origin in rows.
 * @param paint Tint and blender for the masked region.
 */
void Mask(
    SkCanvas&         canvas,
    const SkImage&    image,
    SkSamplingOptions sampling,
    float             x,
    float             y,
    const SkPaint&    paint) {
    SkAutoCanvasRestore restore(&canvas, true);
    const auto          matrix = SkMatrix::Translate(x, y);
    auto shader = image.makeShader(SkTileMode::kDecal, SkTileMode::kDecal, sampling, &matrix);
    Check(bool(shader));
    canvas.clipShader(std::move(shader));
    canvas.drawPaint(paint);
}

/**
 * @brief Draw filtered sources or restore a layer with a foreground and backdrop filter.
 * @param target Reference surface used for snapshots and rendering.
 * @param scene Effect family, filter and entry point.
 * @param tile Source image before filtering.
 */
void DrawEffect(SkSurface& target, const SkiaScene& scene, const SkImage& tile) {
    auto&   canvas = *target.getCanvas();
    SkPaint ink;
    ink.setAntiAlias(true);
    const SkSamplingOptions linear(SkFilterMode::kLinear);
    if (scene.family_ == "layer") {
        Check(scene.mode_ < 4 && scene.operation_ == "color");
        /*
         * Restore the filtered foreground over a separately blurred backdrop.
         * The complete group replaces the parent at the requested coverage.
         */
        canvas.clipShader(SkShaders::Color(0xabffffff));
        ink.setColorFilter(SkColorFilters::Matrix(Color(scene.variant_).data()));
        auto blur = SkImageFilters::Blur(2.25f, 3.25f, SkTileMode::kDecal, nullptr);
        Check(bool(blur));
        if (scene.mode_ & 1) {
            ink.setImageFilter(blur);
        }
        canvas.clipRect(SkRect::MakeXYWH(12.25f, 8.5f, 50, 37.5f), true);
        if (scene.mode_ & 2) {
            SkPaint replace;
            replace.setBlendMode(SkBlendMode::kSrc);
            canvas.saveLayer(SkCanvas::SaveLayerRec(nullptr, &replace, blur.get(), 0));
        }
        canvas.saveLayer(nullptr, &ink);
        SkPaint image;
        image.setAntiAlias(true);
        canvas.drawImage(&tile, 19.25f, 15.5f, linear, &image);
        canvas.restore();
        if (scene.mode_ & 2) {
            canvas.restore();
        }
        return;
    }

    Check(scene.mode_ < 2);
    const auto              image = Filter(target, tile, scene.variant_);
    const SkSamplingOptions sampling(scene.mode_ ? SkFilterMode::kLinear : SkFilterMode::kNearest);
    canvas.concat(SkMatrix::MakeAll(1, -.125f, 4, .1875f, 1, -1, 0, 0, 1));
    canvas.clipPath(Curve(), true);
    SkPaint tint;
    tint.setColor(Straight(0xad1283a5));
    if (scene.operation_ == "picture") {
        SkPictureRecorder recorder;
        auto*             recording = recorder.beginRecording(79, 59);
        recording->drawImage(image, 19.25f, 15.5f, sampling, &ink);
        Mask(*recording, *image, sampling, 21, 17, tint);
        canvas.drawPicture(recorder.finishRecordingAsPicture());
    } else if (scene.operation_ == "mask" || scene.operation_ == "snapshot-mask") {
        Mask(canvas, *image, sampling, 19.25f, 15.5f, tint);
    } else if (scene.operation_ == "group") {
        auto blur = SkImageFilters::Blur(2.5f, 2.5f, SkTileMode::kClamp, nullptr);
        Check(bool(blur));
        SkPaint group;
        group.setBlendMode(SkBlendMode::kSrc);
        canvas.clipShader(SkShaders::Color(0xc4ffffff));
        canvas.clipRect(SkRect::MakeXYWH(6, 5, 58, 43), true);
        canvas.saveLayer(SkCanvas::SaveLayerRec(nullptr, &group, blur.get(), 0));
        canvas.drawImage(image, 19.25f, 15.5f, sampling, &ink);
        canvas.restore();
    } else {
        Check(scene.operation_ == "image" || scene.operation_ == "snapshot");
        canvas.drawImage(image, 19.25f, 15.5f, sampling, &ink);
    }
}

/**
 * @brief Replay a blend across geometry, layers, sampled paints or image filters.
 * @param target Active reference target.
 * @param scene Blend name, draw kind and antialiasing bit.
 * @param tile Shared unfiltered bitmap.
 */
void DrawBlend(SkSurface& target, const SkiaScene& scene, const SkImage& tile) {
    Check(scene.mode_ < 2);
    auto&      canvas = *target.getCanvas();
    const bool aa     = scene.mode_;
    const auto kind   = scene.operation_;
    canvas.clipRect(SkRect::MakeXYWH(5.5f, 6.75f, 64.5f, 44), aa);
    SkPaint paint;
    Blend(paint, scene.variant_);
    paint.setAntiAlias(aa);
    /*
     * SetOpacity scales geometric coverage after blending. Scaling source
     * alpha instead would erase too much destination for Clear and Src.
     */
    canvas.clipShader(SkShaders::Color(0xb3ffffff));
    paint.setColor(Straight(0xc0a1532d));
    const SkSamplingOptions linear(SkFilterMode::kLinear);
    if (kind == "layer") {
        canvas.clipRect(SkRect::MakeXYWH(13, 9, 46, 38), aa);
        paint.setAlpha(255);
        canvas.saveLayer(nullptr, &paint);
        SkPaint image;
        image.setAntiAlias(true);
        canvas.drawImage(&tile, 19.25f, 15.5f, linear, &image);
        canvas.restore();
    } else if (kind == "image" || kind == "image-chain") {
        paint.setAlpha(255);
        auto image =
            kind == "image" ? sk_ref_sp(&tile) : sk_sp<const SkImage>(Filter(target, tile, kind));
        canvas.drawImage(image.get(), 19.25f, 15.5f, linear, &paint);
    } else if (kind == "mask") {
        Mask(canvas, tile, linear, 19.25f, 15.5f, paint);
    } else if (kind == "region") {
        SkRegion region(SkIRect::MakeLTRB(8, 9, 49, 37));
        Check(region.op(SkIRect::MakeLTRB(35, 25, 60, 49), SkRegion::kUnion_Op));
        canvas.drawRegion(region, paint);
    } else {
        if (kind == "gradient" || kind == "pattern") {
            auto shader = Source(scene, tile);
            Check(bool(shader));
            paint.setShader(std::move(shader));
            paint.setAlpha(255);
        } else if (kind == "stroke" || kind == "fill-stroke") {
            paint.setStyle(
                kind == "stroke" ? SkPaint::kStroke_Style : SkPaint::kStrokeAndFill_Style);
            paint.setStrokeWidth(2.75f);
            paint.setStrokeMiter(10);
        } else {
            Check(kind == "fill");
        }
        canvas.drawPath(Curve(), paint);
    }
}

/**
 * @brief Compare native SkPathOps, integer regions, and dash/cap/join combinations.
 * @param canvas Reference target.
 * @param scene Boolean operation or pen configuration.
 */
void Geometry(SkCanvas& canvas, const SkiaScene& scene) {
    Check(scene.mode_ < 4);
    SkPaint paint;
    paint.setAntiAlias(scene.mode_ & 1);
    paint.setColor(Straight(0xc053629a));
    if (scene.family_ == "pen") {
        const auto cap  = scene.variant_;
        const auto join = scene.operation_;
        Check(
            (cap == "butt" || cap == "round" || cap == "square") &&
            (join == "miter" || join == "round" || join == "bevel"));
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(2.5f);
        paint.setStrokeMiter(10);
        paint.setStrokeCap(
            cap == "butt"    ? SkPaint::kButt_Cap
            : cap == "round" ? SkPaint::kRound_Cap
                             : SkPaint::kSquare_Cap);
        paint.setStrokeJoin(
            join == "miter"   ? SkPaint::kMiter_Join
            : join == "round" ? SkPaint::kRound_Join
                              : SkPaint::kBevel_Join);
        if (scene.mode_ & 2) {
            constexpr float kDashes[]{3.5f, 1.75f, 2.25f, 1.5f};
            auto            effect = SkDashPathEffect::Make(kDashes, -1.25f);
            Check(bool(effect));
            paint.setPathEffect(std::move(effect));
        }
        SkPathBuilder path;
        path.moveTo(8.5f, 11.5f).lineTo(31, 44).lineTo(42, 7).lineTo(68, 38);
        canvas.drawPath(path.detach(), paint);
        return;
    }
    const auto    rule  = scene.mode_ & 2 ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding;
    const auto    curve = Curve(rule);
    SkPathBuilder builder;
    builder.setFillType(rule);
    builder.addRect(SkRect::MakeXYWH(24, 15.25f, 39.75f, 36));
    const auto           rect = builder.detach();
    constexpr std::array kNames{"union", "intersection", "difference", "xor", "reverse_difference"};
    constexpr std::array kPath{
        kUnion_SkPathOp,
        kIntersect_SkPathOp,
        kDifference_SkPathOp,
        kXOR_SkPathOp,
        kReverseDifference_SkPathOp};
    constexpr std::array kRegion{
        SkRegion::kUnion_Op,
        SkRegion::kIntersect_Op,
        SkRegion::kDifference_Op,
        SkRegion::kXOR_Op,
        SkRegion::kReverseDifference_Op};
    const auto at = std::find(kNames.begin(), kNames.end(), scene.variant_);
    Check(at != kNames.end());
    const auto index = at - kNames.begin();
    if (scene.operation_ == "path") {
        const auto result = Op(curve, rect, kPath[index]);
        Check(result.has_value());
        canvas.drawPath(*result, paint);
    } else {
        Check(scene.operation_ == "region");
        const SkRegion clip(SkIRect::MakeWH(79, 59));
        SkRegion       a, b;
        Check(a.setPath(curve, clip) && b.setPath(rect, clip));
        Check(a.op(b, kRegion[index]));
        canvas.drawRegion(a, paint);
    }
}
}

/**
 * @brief Initialize an independent background, then replay one balanced scene.
 * @param target Native raster or recorder-backed surface.
 * @param scene Unique operation and parameter selection.
 * @param tile Original source image.
 * @throws std::runtime_error If a setup operation fails or a state escapes its recipe.
 */
void DrawSkiaScene(SkSurface& target, const SkiaScene& scene, const SkImage& tile) {
    auto& canvas = *target.getCanvas();
    Check(canvas.getSaveCount() == 1);
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.clear(Straight(0x96452180));
    SkPaint ink;
    ink.setColor(Straight(0x80502a27));
    canvas.drawRect(SkRect::MakeXYWH(28, 11, 9, 35), ink);
    if (scene.family_ == "blend") {
        DrawBlend(target, scene, tile);
    } else if (scene.family_ == "source") {
        auto shader = Source(scene, tile);
        Check(bool(shader));
        ink.setShader(std::move(shader));
        ink.setAlpha(255);
        canvas.drawPaint(ink);
    } else if (scene.family_ == "image" || scene.family_ == "layer") {
        DrawEffect(target, scene, tile);
    } else {
        Check(scene.family_ == "boolean" || scene.family_ == "pen");
        Geometry(canvas, scene);
    }
    Check(canvas.getSaveCount() == 2);
}
}
