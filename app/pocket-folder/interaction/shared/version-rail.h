/**
 * @file version-rail.h
 * @brief Draw one reusable segment of a file or workspace timeline.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_SHARED_VERSION_RAIL_H
#define APP_POCKET_FOLDER_INTERACTION_SHARED_VERSION_RAIL_H

#include "view.h"
#include <algorithm>
#include <array>
#include <include/core/SkCanvas.h>
#include <include/core/SkPaint.h>
#include <include/core/SkPathBuilder.h>
#if __has_include(<include/effects/SkGradient.h>)
#include <include/effects/SkGradient.h>
#else
#include <include/effects/SkGradientShader.h>
#endif

namespace XOS::PocketFolder {

/**
 * @brief Keep a snapshot's color stable across the workspace, file and search views.
 * @param version Snapshot identifier, zero for the current files.
 * @return Accessible accent on a charcoal background.
 */
[[nodiscard]] constexpr SkColor VersionInk(std::int64_t version) {
    constexpr std::array<SkColor, 7> colors{
        0xffffbd81, 0xff8ac6ff, 0xff73dfca, 0xffffa8d4, 0xffe1b1ff, 0xffffd47d, 0xffb0e596};
    return version > 0 ? colors[static_cast<std::uint64_t>(version) % colors.size()] : 0xffffce72;
}

/**
 * @brief Bit masks for the visible portions of three non-overlapping graph lanes.
 */
struct VersionTracks {
    std::uint8_t start_   = 0;
    std::uint8_t end_     = 0;
    std::uint8_t through_ = 0;
};

/**
 * @brief Keep the preview cursor independent of the live position.
 */
class VersionRail final : public UI::Element {
public:

    /**
     * @brief Rebind all flags on reuse, including first and last endpoints.
     * @param above Preceding visible accent, transparent at the start.
     * @param below Following visible accent, transparent at the end.
     * @param current Whether this is the live position.
     * @param selected Whether the inspector previews this row.
     * @param version Snapshot identifier or zero for working files.
     * @param offset Additional vertical space for a date header.
     * @param tracks Clipped incoming and outgoing graph segments.
     */
    void Bind(
        SkColor       above,
        SkColor       below,
        bool          current,
        bool          selected,
        std::int64_t  version,
        float         offset = 0,
        VersionTracks tracks = {}) {
        tracks_ = tracks;
        if (above_ != above || below_ != below || ink_ != VersionInk(version) ||
            offset_ != offset) {
            gradient_.reset();
        }
        above_    = above;
        below_    = below;
        current_  = current;
        selected_ = selected;
        offset_   = offset;
        draft_    = !version;
        ink_      = VersionInk(version);
        Invalidate();
    }

private:

    /**
     * @brief Draw only the portion inside this recycled row, including date separators.
     * @param canvas Local drawing surface.
     * @param x Horizontal position of the main line.
     * @param y Center of the current marker.
     * @param height Row height including its optional date header.
     */
    void PaintTracks(SkCanvas& canvas, float x, float y, float height) const {
        SkPaint stroke;
        stroke.setAntiAlias(true);
        stroke.setColor(0xffc4a0ff);
        stroke.setStyle(SkPaint::kStroke_Style);
        stroke.setStrokeWidth(1.5f);
        for (int i = 0; i < 3; ++i) {
            const auto  lane = 1u << i;
            const float side = x + 19 + 5 * i;
            if (tracks_.through_ & lane) {
                canvas.drawLine(side, 0, side, height, stroke);
            }
            if (tracks_.start_ & lane) {
                SkPathBuilder path;
                path.moveTo(x, y);
                path.cubicTo(x, y + 14, side, y + 8, side, y + 25);
                path.lineTo(side, height);
                canvas.drawPath(path.detach(), stroke);
            }
            if (tracks_.end_ & lane) {
                SkPathBuilder path;
                path.moveTo(side, 0);
                path.lineTo(side, y - 25);
                path.cubicTo(side, y - 8, x, y - 14, x, y);
                canvas.drawPath(path.detach(), stroke);
            }
        }
    }

    /**
     * @brief Share a midpoint color at each row boundary, including across date headers.
     * @param y Local position of the version marker.
     * @param height Height of the recycled row.
     */
    void UpdateGradient(float y, float height) {
        if (gradient_ && gradient_height_ == height) {
            return;
        }
        const auto midpoint = [this](SkColor c) {
            if (!c) {
                return ink_;
            }
            return SkColorSetRGB(
                (SkColorGetR(ink_) + SkColorGetR(c)) / 2,
                (SkColorGetG(ink_) + SkColorGetG(c)) / 2,
                (SkColorGetB(ink_) + SkColorGetB(c)) / 2);
        };
        const SkPoint points[]{
            {0,      0},
            {0, height}
        };
        const float positions[]{0, y / height, 1};
#if __has_include(<include/effects/SkGradient.h>)
        const SkColor4f colors[]{
            SkColor4f::FromColor(midpoint(above_)),
            SkColor4f::FromColor(ink_),
            SkColor4f::FromColor(midpoint(below_))};
        const SkGradient gradient(SkGradient::Colors(colors, positions, SkTileMode::kClamp), {});
        gradient_ = SkShaders::LinearGradient(points, gradient);
#else
        const SkColor colors[]{midpoint(above_), ink_, midpoint(below_)};
        gradient_ = SkGradientShader::MakeLinear(points, colors, positions, 3, SkTileMode::kClamp);
#endif
        gradient_height_ = height;
    }

    /**
     * @brief Paint the spine behind the marker without allocating views per segment.
     * @param canvas Local drawing surface.
     * @param bounds Local drawing bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        const auto x = std::min(24.f, bounds.centerX());
        const auto y = bounds.centerY() + offset_ * .5f;
        PaintTracks(canvas, x, y, bounds.height());
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setStrokeWidth(1.5f);
        if ((above_ || below_) && y > 0 && y < bounds.height()) {
            UpdateGradient(y, bounds.height());
            paint.setShader(gradient_);
        }
        paint.setColor(SkColorSetA(ink_, 168));
        if (draft_ && below_) {
            for (float start = y; start < bounds.height(); start += 7) {
                canvas.drawLine(x, start, x, std::min(start + 3, bounds.height()), paint);
            }
        } else if (above_ == VersionInk(0)) {
            // Continue the draft dashes from the previous row through the date label.
            for (float start = 1; start < y; start += 7) {
                canvas.drawLine(x, start, x, std::min(start + 3, y), paint);
            }
            if (below_) {
                canvas.drawLine(x, y, x, bounds.height(), paint);
            }
        } else {
            canvas.drawLine(x, above_ ? 0 : y, x, below_ ? bounds.height() : y, paint);
        }
        paint.setShader(nullptr);
        if (selected_ || current_ || bounds.width() >= 55) {
            paint.setColor(SkColorSetA(ink_, selected_ ? 66 : 32));
            canvas.drawCircle(x, y, selected_ ? 11 : 8, paint);
        }
        if (selected_) {
            paint.setColor(ink_);
            for (int i = 0; i < 7; ++i) {
                const float h = (7 - i) * .64f;
                canvas.drawLine(x - 19 + i, y - h, x - 19 + i, y + h, paint);
            }
        }
        paint.setColor(selected_ ? ink_ : kCanvas);
        canvas.drawCircle(x, y, selected_ ? 6 : 4, paint);
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(1.8f);
        paint.setColor(selected_ ? 0xfffeece3 : ink_);
        canvas.drawCircle(x, y, selected_ ? 6 : 4, paint);
    }

    // Recycled row geometry and cursor state.
    SkColor         above_ = SK_ColorTRANSPARENT;
    SkColor         below_ = SK_ColorTRANSPARENT;
    sk_sp<SkShader> gradient_;
    float           gradient_height_ = 0;
    bool            current_         = false;
    bool            selected_        = false;
    float           offset_          = 0;
    SkColor         ink_             = kLink;
    bool            draft_           = false;
    VersionTracks   tracks_;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_SHARED_VERSION_RAIL_H
