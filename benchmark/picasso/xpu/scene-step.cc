/**
 * @file scene-step.cc
 * @brief Deterministic mixtures of geometry, sampled paints, state stacks and effects.
 */

#include "scene-step.h"
#include "../test-font.h"

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace XOS::Picasso::Benchmark {

namespace {

/**
 * @brief Restore only states pushed by the current recipe.
 * @param canvas Borrowed destination on the recording thread.
 * @throws std::runtime_error On save-stack underflow.
 */
void Restore(Canvas& canvas) {
    if (!canvas.Restore()) {
        throw std::runtime_error("Scene save stack underflow");
    }
}

}

/**
 * @brief Draw random values in a fixed order across standard library implementations.
 * @param random Reproducible scene-local engine.
 * @param index Position within the ordered frame.
 */
SceneStep::SceneStep(std::mt19937& random, unsigned index) {
    /*
     * Start with geometry and include one guaranteed layer and an arbitrary
     * blend in each sequence. Both canvases replay the same choices.
     */
    constexpr unsigned kOriginalKinds = 18;
    kind_                             = random() % kOriginalKinds;
    if (index == 0) {
        kind_ %= 6;
    } else if (index == 4) {
        kind_ = 11 + random() % 3;
    }
    /*
     * Preserve the original seed stream for the short test. Each long frame
     * adds a complete set of extended operations followed by random mixtures.
     */
    if (index >= 8 && index < 16) {
        kind_ = kOriginalKinds + index - 8;
    } else if (index >= 16) {
        kind_ = random() % names_.size();
    }
#if !defined(XOS_PICASSO_HAS_SVG)
    if (kind_ == 16) {
        kind_ = 15;
    }
#endif
#if !defined(XOS_PICASSO_HAS_FONTS)
    if (kind_ == 17 || kind_ == 24) {
        kind_ = 1;
    }
#endif
    source_    = random() % 8;
    clip_      = random() % 8;
    transform_ = random() % 7;
    blend_ =
        index % 8 == 6 || (index && random() % 7 == 0)
            ? static_cast<BlendOperator>(random() % (unsigned(BlendOperator::HSL_LUMINOSITY) + 1))
            : BlendOperator::SOURCE_OVER;
    rule_   = random() % 2 ? FillRule::WINDING : FillRule::EVEN_ODD;
    smooth_ = random() % 3 != 0;
    flush_  = random() % 4 == 0 || blend_ != BlendOperator::SOURCE_OVER;

    /*
     * Quarter-pixel phases include exact half-pixel ties and samples outside
     * all four attachment edges. Integer translations also exercise image blits.
     */
    const unsigned units = random() % 3 ? 4 : 1;
    box_.x_              = double(random() % (114 * units)) / units - 7;
    box_.y_              = double(random() % (76 * units)) / units - 6;
    box_.width_          = double(1 + random() % (74 * units)) / units;
    box_.height_         = double(1 + random() % (59 * units)) / units;
    for (auto& value : choices_) {
        value = random();
    }
}

/**
 * @brief Generate curves, holes and open or crossing contours in user space.
 * @return Path with the selected fill convention.
 */
Path SceneStep::Outline() const {
    const auto [x, y, w, h] = box_;
    Path path;
    path.SetFillRule(rule_);
    switch (choices_[0] % 5) {
    case 0:
        path.AddRectangle({x, y}, w, h);
        path.AddRectangle({x + w / 4, y + h / 4}, w / 2, h / 2);
        break;
    case 1:
        path.MoveTo({x, y});
        path.LineTo({x + w, y + h});
        path.LineTo({x + w, y});
        path.LineTo({x, y + h});
        path.Close();
        break;
    case 2:
        path.Arc({x + w / 2, y + h / 2}, (w + h) / 4, 0.125, 2 * std::numbers::pi);
        path.Close();
        break;
    default:
        path.MoveTo({x, y + h / 2});
        path.CubicTo({x - 4, y - h / 2}, {x + w, y + h}, {x + w, y});
        path.QuadraticTo({x + w, y + 2 * h}, {x, y + h});
        if (choices_[0] % 5 == 3) {
            path.Close();
        }
        break;
    }
    return path;
}

/**
 * @brief Produce disjoint, touching and partially overlapping clip bands.
 * @return Region in integer device coordinates.
 */
Region SceneStep::Bands() const {
    const int       dx = int(choices_[1] % 19), dy = int(choices_[2] % 13);
    const PixelRect cells[] = {
        {     -7, dy, 51 + dx,      44},
        {     32, 28,      87, 76 - dy},
        {89 + dx,  9,     147,      81},
        {     dx, 67,      61,     105}
    };
    const Region region(cells);
    return region.Combine(Region({21, 18, 113, 87}), static_cast<PathOperation>(choices_[3] % 5));
}

/**
 * @brief Resolve the same source and pen for both renderers.
 * @param tile Premultiplied pattern image.
 * @return Owned paint with no borrowed temporary stops or dashes.
 */
Paint SceneStep::Ink(const Image& tile) const {
    Paint      ink;
    const auto color = choices_[4];
    ink.SetColor(color >> 16, color >> 8, color, 64 + (color >> 24) % 192);
    ink.SetAntialias(smooth_);
    ink.SetFillRule(rule_);
    ink.SetOpacity(choices_[5] % 3 ? 49 + choices_[6] % 207 : 255);
    ink.SetImageFilter(choices_[7] % 2 ? ImageFilter::BILINEAR : ImageFilter::NEAREST);
    ink.SetTolerance(choices_[8] % 2 ? 0.1 : 0.25);
    if (kind_ < 11 || kind_ >= 14) {
        ink.SetOperator(blend_);
    }

    /*
     * Include translucent stops, transformed paint space and all extension modes.
     */
    const ColorStop stops[] = {
        {   0, 0x40221133},
        {0.43, 0xeb3b72ac},
        {   1, 0xffdb6723}
    };
    const auto  extend        = static_cast<GradientExtend>(choices_[9] % 4);
    const auto  interpolation = static_cast<GradientInterpolation>(choices_[10] % 2);
    const Point from{box_.x_, box_.y_}, to{box_.x_ + 32, box_.y_ + 17};
    if (source_ == 0) {
        auto gradient = Gradient::Linear(from, to, stops, extend, interpolation);
        gradient.SetUserTransform({1, 0.125, 0, 1, 3.5, -1});
        ink.SetGradient(std::move(gradient));
    } else if (source_ == 1) {
        ink.SetGradient(
            Gradient::Radial(from, 0, {from.x_ + 3, from.y_}, 24, stops, extend, interpolation));
    } else if (source_ == 2) {
        ink.SetGradient(Gradient::Conic(to, 0.2, stops));
    } else if (source_ == 3) {
        ink.SetImagePattern(
            tile,
            static_cast<ImageExtend>(choices_[9] % 4),
            {1.25, 0, 0.0625, 1, from.x_, from.y_});
    }
    if (kind_ == 2 || kind_ == 3) {
        constexpr double kDashes[]{4, 1, 2, 3};
        StrokeStyle      stroke;
        stroke.width_ = 0.25 * (1 + choices_[11] % 33);
        stroke.cap_   = static_cast<LineCap>(choices_[12] % 3);
        stroke.join_  = static_cast<LineJoin>(choices_[13] % 3);
        if (choices_[14] % 2) {
            stroke.dashes_      = kDashes;
            stroke.dash_offset_ = double(choices_[15] % 32) / 4 - 4;
        }
        ink.SetStrokeStyle(stroke);
        ink.SetStyle(kind_ == 2 ? PaintStyle::STROKE : PaintStyle::FILL_AND_STROKE);
    }
    return ink;
}

/**
 * @brief Combine independent blur axes, color operations and group opacity.
 * @param canvas Borrowed active canvas.
 * @param tile Immutable foreground image.
 * @param ink Paint for drawing the group's vector contour.
 * @throws std::runtime_error On failed composition or state imbalance.
 */
void SceneStep::Layer(Canvas& canvas, const Image& tile, const Paint& ink) const {
    constexpr double   kSigma[]{0, 0.75, 1.875, 2, 3.25, 6, 12, 24, 43, 44};
    const auto         edge    = choices_[16] % 2 ? BlurEdge::CLAMP : BlurEdge::TRANSPARENT;
    const auto         quality = choices_[17] % 9 ? BlurQuality::FAST : BlurQuality::EXACT;
    const unsigned     count   = quality == BlurQuality::FAST ? std::size(kSigma) : 6;
    const GaussianBlur blur(
        kSigma[choices_[18] % count], kSigma[choices_[19] % count], quality, edge);
    const GaussianBlur background(2 + choices_[20] % 7, BlurQuality::FAST, edge);
    const ColorFilter  filters[]{
        ColorFilter::Grayscale(),
        ColorFilter::Invert(),
        ColorFilter::Saturation(0.625),
        ColorFilter::Saturation(1.3),
        ColorFilter({0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0.75, 0.1})};
    Paint group;
    group.SetOperator(blend_);
    group.SetAntialias(smooth_);
    group.SetOpacity(choices_[21] % 3 ? 48 + choices_[22] % 208 : 255);
    if (kind_ != 12 || choices_[15] % 2) {
        group.SetContentBlur(&blur);
    }
    if (kind_ == 12 || (kind_ == 13 && choices_[14] % 2)) {
        group.SetBackgroundBlur(&background);
    }
    if (choices_[13] % 3) {
        group.SetLayerColorFilter(&filters[choices_[12] % std::size(filters)]);
    }
    if (choices_[23] % 2) {
        canvas.SaveLayer(box_, group);
    } else {
        canvas.SaveLayer(group);
    }
    canvas.Draw(Outline(), ink);
    if (kind_ == 13) {
        Paint inner;
        inner.SetContentBlur(&background);
        canvas.SaveLayer(inner);
    }
    canvas.DrawImage(tile, {box_.x_, box_.y_});
    if (kind_ == 13) {
        Restore(canvas);
    }
    Restore(canvas);
}

/**
 * @brief Execute one operation with a balanced clip, transform and layer stack.
 * @param canvas Destination preserving the previous step's pixels.
 * @param tile Sprite shared by all steps of this scene.
 * @throws std::runtime_error On a renderer or state-stack failure.
 */
void SceneStep::Draw(Canvas& canvas, const Image& tile) const {
    canvas.Save();
    if (clip_ == 0 || clip_ == 2) {
        canvas.Clip(Bands());
    }
    if (clip_ == 1 || clip_ == 2) {
        Path path;
        path.MoveTo({6.25, 9});
        path.QuadraticTo({74, -13}, {123, 26.5});
        path.LineTo({104, 89});
        path.LineTo({14, 73});
        path.Close();
        canvas.Clip(path);
    } else if (clip_ == 3) {
        Path path;
        path.AddRectangle({9, 11}, 99, 67);
        canvas.Clip(path);
    }
    constexpr Affine kTransforms[] = {
        {},
        {},
        {1, 0, 0, 1, 3, -2},
        {1, 0, 0, 1, 0.5, 0.25},
        {0.875, 0, 0, 1.125, 1, 3},
        {-1, 0, 0, 1, 133, 0},
        {1, 0.1875, -0.125, 1, 4, -9}
    };
    canvas.Concat(kTransforms[transform_]);
    const auto  ink = Ink(tile);
    const Point origin{box_.x_, box_.y_};
    switch (kind_) {
    case 0: canvas.DrawRect(box_, ink); break;
    case 1:
    case 2:
    case 3: canvas.Draw(Outline(), ink); break;
    case 4: {
        Path operand;
        operand.AddRectangle({origin.x_ + 2, origin.y_ - 3}, 23.75, 31.5);
        const auto op = static_cast<PathOperation>(choices_[10] % 5);
        canvas.Draw(Outline().Combine(operand, op), {0.25, -0.5}, ink);
        break;
    }
    case 5:  canvas.DrawRegion(Bands(), ink); break;
    case 6:  canvas.Clear(Bands(), 0x70584536); break;
    case 7:  canvas.DrawImage(tile, origin, ink); break;
    case 8:  canvas.DrawImage(ImageSnapshot(tile), origin, ink); break;
    case 9:  canvas.DrawMask(tile, origin, ink); break;
    case 10: canvas.DrawPaint(ink); break;
    case 11:
    case 12:
    case 13: Layer(canvas, tile, ink); break;
    case 14: {
        ImageEffects effects;
        effects.Add(DropShadow({-2.25, 3}, 1 + choices_[6] % 6, 0x90403020));
        auto filtered = ink;
        filtered.SetImageEffects(&effects);
        canvas.DrawImage(tile, origin, filtered);
        break;
    }
    case 15: {
        CanvasRecorder recorder(canvas.Width(), canvas.Height());
        auto&          target = *recorder.GetCanvas();
        target.DrawRect(box_, ink);
        target.DrawImage(tile, origin);
        recorder.Finish().Replay(canvas);
        break;
    }
#if defined(XOS_PICASSO_HAS_SVG)
    case 16: {
        static const auto document = SvgDocument::Parse(
            R"svg(<svg viewBox="0 0 32 32"><g opacity=".8">
            <circle cx="14" cy="15" r="11" fill="#27aab6"/>
            <path d="M3 4Q29 3 25 30Z" fill="#a945ef"/></g></svg>)svg");
        document.Draw(canvas, box_);
        break;
    }
#endif
#if defined(XOS_PICASSO_HAS_FONTS)
    case 17: {
        static const TrueTypeFont font(Benchmark::MakeTestFont());
        GlyphCache                glyphs(font);
        canvas.DrawText(
            "A\xF0\x90\x90\x80"
            "AA",
            {origin.x_, origin.y_ + 14},
            glyphs,
            ink);
        break;
    }
#endif
    default: DrawComplex(canvas, tile, ink); break;
    }
    Restore(canvas);
    if (flush_) {
        canvas.Flush();
    }
}

/**
 * @brief Exercise filtered image sources, nested groups and derived geometry in one frame.
 * @param canvas Destination with the selected transform and clip already installed.
 * @param tile Immutable source shared with the software replay.
 * @param ink Borrowed drawing configuration.
 * @throws std::runtime_error If replay or group restoration fails.
 */
void SceneStep::DrawComplex(Canvas& canvas, const Image& tile, const Paint& ink) const {
    /*
     * Keep the rotation center in the sprite so the tilted image crosses
     * fractional clip edges instead of rotating around the target origin.
     */
    const double angle = (int(choices_[6] % 13) - 6) * std::numbers::pi / 24;
    const double c = std::cos(angle), s = std::sin(angle);
    const Point  origin{box_.x_, box_.y_};
    const Point  center{box_.x_ + 18.5, box_.y_ + 14.5};
    canvas.Concat(
        {c, s, -s, c, center.x_ * (1 - c) + center.y_ * s, center.y_ * (1 - c) - center.x_ * s});
    if (kind_ <= 21) {
        /*
         * Vary ordering, alpha, edge extension and blur axes. Take the paint
         * snapshot before changing the builder to detect accidental borrowing.
         */
        const auto         edge    = choices_[7] % 2 ? BlurEdge::CLAMP : BlurEdge::TRANSPARENT;
        const auto         quality = choices_[8] % 3 ? BlurQuality::FAST : BlurQuality::EXACT;
        const GaussianBlur blur(
            (choices_[9] % 17) * 0.25, (choices_[10] % 13) * 0.25, quality, edge);
        ImageEffects effects;
        if (choices_[11] % 2) {
            effects.Add(blur);
        }
        switch (choices_[12] % 8) {
        case 0: effects.Add(ColorFilter::Brightness(1.25)); break;
        case 1: effects.Add(ColorFilter::Contrast(0.3)); break;
        case 2: effects.Add(ColorFilter::Sepia(0.85)); break;
        case 3: effects.Add(ColorFilter::HueRotate(angle * 3)); break;
        case 4: effects.Add(ColorFilter::Grayscale()); break;
        case 5: effects.Add(ColorFilter::Saturation(1.4)); break;
        case 6: effects.Add(ColorFilter::Invert()); break;
        default:
            effects.Add(
                ColorFilter({0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0.5, 0, 0, 0.45, 0}));
            break;
        }
        if (!(choices_[11] % 2)) {
            effects.Add(blur);
        }
        if (choices_[13] % 2) {
            effects.Add(DropShadow({-1.25, 2.5}, 1.5, 0x80201060));
        }
        effects.Add(ColorFilter::Opacity(0.75));
        Paint filtered = ink;
        filtered.SetImageEffects(&effects);
        effects.Add(ColorFilter::Opacity(0));
        if (kind_ == 18) {
            canvas.DrawImage(tile, origin, filtered);
        } else if (kind_ == 19) {
            canvas.DrawMask(ImageSnapshot(tile), origin, filtered);
        } else if (kind_ == 20) {
            CanvasRecorder      recorder(canvas.Width(), canvas.Height());
            auto&               recording = *recorder.GetCanvas();
            const ImageSnapshot snapshot(tile);
            recording.Save();
            recording.Clip(Outline(), ink);
            recording.DrawImage(snapshot, origin, filtered);
            recording.DrawMask(snapshot, {origin.x_ + 9, origin.y_ + 5}, filtered);
            Restore(recording);
            recorder.Finish().Replay(canvas);
        } else {
            /*
             * Stack three crops over an existing scene. The backdrop needs
             * neighboring parent samples outside its restored rectangle.
             */
            Paint      group;
            const auto adjustment = ColorFilter::Contrast(1.25);
            group.SetOpacity(187);
            group.SetBackgroundBlur(&blur);
            canvas.SaveLayer({origin.x_ - 2, origin.y_ - 3, 48.5, 35.75}, group);
            group.SetBackgroundBlur(nullptr);
            group.SetLayerColorFilter(&adjustment);
            canvas.SaveLayer(group);
            group.SetContentBlur(&blur);
            canvas.SaveLayer({origin.x_, origin.y_, 39, 31}, group);
            canvas.DrawImage(ImageSnapshot(tile), origin, filtered);
            Restore(canvas);
            canvas.Draw(Outline(), ink);
            Restore(canvas);
            Restore(canvas);
        }
        return;
    }
    if (kind_ == 22) {
        Paint binary = ink;
        binary.SetAntialias(Antialias::NONE);
        canvas.Clip(Outline(), binary);
        canvas.ResetTransform();
        canvas.DrawPaint(ink);
    } else if (kind_ == 23) {
        const auto region = Outline().ToRegion(Bands());
        canvas.DrawRegion(region.Translated(-1, 1), ink);
        canvas.ResetClip();
        canvas.Draw(region.ToPath(), {0.5, 0.5}, ink);
#if defined(XOS_PICASSO_HAS_FONTS)
    } else if (kind_ == 24) {
        static const TrueTypeFont font(Benchmark::MakeTestFont());
        GlyphCache                glyphs(font);
        const TextOptions         options{11.25, 42, 13, static_cast<TextAlign>(choices_[2] % 3)};
        const auto                layout = glyphs.Layout("AA AA AA\nAAA", options);
        canvas.DrawText(*layout, {origin.x_, origin.y_ + 12}, ink);
#endif
    } else if (kind_ == 25) {
        /*
         * Combine opposite winding, narrow gaps, an open curve and a
         * repeated closing vertex without feeding a flattened path back.
         */
        Path        mixed = Outline();
        const Point triangle[]{
            origin, {origin.x_ + 45, origin.y_ + 1.25},
             { origin.x_ + 3,   origin.y_ + 40}
        };
        mixed.AddPolygon(triangle);
        Path loop;
        loop.Arc(center, 12, 0, -2 * std::numbers::pi);
        loop.Close();
        mixed.Append(loop);
        mixed.MoveTo(origin);
        mixed.CubicTo({center.x_, origin.y_ - 25}, {origin.x_ - 21, center.y_}, center);
        canvas.Draw(mixed, ink);
    } else {
        throw std::runtime_error("Unknown scene step");
    }
}

}
