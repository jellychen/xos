/**
 * @file color-picker-surface.cc
 * @brief Draws native color gradients and maps pointer and keyboard input to HSV.
 */

#include "color-picker-surface.h"

#include "platform/text-input-event.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkShader.h"
#if __has_include("include/effects/SkGradient.h")
#include "include/effects/SkGradient.h"
#else
#include "include/effects/SkGradientShader.h"
#endif

#include <algorithm>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Draw a clamped gradient over the requested rectangle.
 * @tparam Count Number of evenly spaced stops.
 * @param canvas Drawing destination.
 * @param bounds Gradient fill rectangle.
 * @param colors Color stops.
 * @param vertical True for a top-to-bottom gradient.
 */
template <std::size_t Count>
void DrawGradient(
    SkCanvas&                         canvas,
    SkRect                            bounds,
    const std::array<SkColor, Count>& colors,
    bool                              vertical = false) {
    const SkPoint stops[]{
        {bounds.left(), bounds.top()},
        vertical ? SkPoint::Make(bounds.left(), bounds.bottom())
                 : SkPoint::Make(bounds.right(), bounds.top()),
    };
    SkPaint paint;
#if __has_include("include/effects/SkGradient.h")
    std::array<SkColor4f, Count> linear;
    std::ranges::transform(colors, linear.begin(), SkColor4f::FromColor);
    const SkGradient gradient(SkGradient::Colors(linear, SkTileMode::kClamp), {});
    paint.setShader(SkShaders::LinearGradient(stops, gradient));
#else
    paint.setShader(SkGradientShader::MakeLinear(
        stops, colors.data(), nullptr, static_cast<int>(Count), SkTileMode::kClamp));
#endif
    canvas.drawRect(bounds, paint);
}

/**
 * @brief Paint a small checkerboard under transparent colors.
 * @param canvas Destination clipped to the shape.
 * @param bounds Logical checkerboard extent.
 */
void DrawCheckerboard(SkCanvas& canvas, SkRect bounds) {
    constexpr float kCell = 4;
    SkPaint         paint;
    paint.setColor(0xFFFFFFFF);
    canvas.drawRect(bounds, paint);
    paint.setColor(0xFFDCE5E6);
    bool offset = false;
    for (auto y = bounds.top(); y < bounds.bottom(); y += kCell) {
        for (auto x = bounds.left() + (offset ? kCell : 0); x < bounds.right(); x += 2 * kCell) {
            canvas.drawRect(SkRect::MakeXYWH(x, y, kCell, kCell), paint);
        }
        offset = !offset;
    }
}

}

/**
 * @brief Bind a surface to the dialog's model.
 * @param kind Fixed display and input role.
 * @param changed Channel update handler.
 */
ColorPickerSurface::ColorPickerSurface(Kind kind, ChangeHandler changed)
    : kind_(kind), changed_(std::move(changed)) {
}

/**
 * @brief Refresh the displayed marker only when its model changes.
 * @param hsv Hue, saturation and value.
 * @param color ARGB preview.
 */
void ColorPickerSurface::SetChannels(const std::array<float, 3>& hsv, SkColor color) noexcept {
    if (hsv_ != hsv || color_ != color) {
        hsv_   = hsv;
        color_ = color;
        Invalidate();
    }
}

/**
 * @brief Reserve space around the marker at extreme coordinates.
 * @param bounds Control's local extent.
 * @return Interactive track.
 */
SkRect ColorPickerSurface::GetTrack(const SkRect& bounds) const noexcept {
    return kind_ == Kind::PREVIEW ? bounds : bounds.makeInset(6, 6);
}

/**
 * @brief Paint the control and the current selection.
 * @param canvas Destination canvas.
 * @param bounds Local drawing extent.
 */
void ColorPickerSurface::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    const auto track = GetTrack(bounds);
    if (track.isEmpty()) {
        return;
    }
    const auto rounded = SkRRect::MakeRectXY(
        track, kind_ == Kind::PLANE ? 10.f : 6.f, kind_ == Kind::PLANE ? 10.f : 6.f);
    float x = track.centerX();
    float y = track.centerY();
    {
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clipRRect(rounded, true);
        switch (kind_) {
        case Kind::PLANE: {
            const float hue[]{hsv_[0] == 360.f ? 0.f : hsv_[0], 1, 1};
            DrawGradient(canvas, track, std::array{SK_ColorWHITE, SkHSVToColor(hue)});
            DrawGradient(canvas, track, std::array{SK_ColorTRANSPARENT, SK_ColorBLACK}, true);
            x = track.left() + track.width() * hsv_[1];
            y = track.bottom() - track.height() * hsv_[2];
            break;
        }
        case Kind::HUE:
            DrawGradient(
                canvas,
                track,
                std::array{
                    SK_ColorRED,
                    SK_ColorYELLOW,
                    SK_ColorGREEN,
                    SK_ColorCYAN,
                    SK_ColorBLUE,
                    SK_ColorMAGENTA,
                    SK_ColorRED});
            x = track.left() + track.width() * (hsv_[0] / 360.f);
            break;
        case Kind::OPACITY:
            DrawCheckerboard(canvas, track);
            DrawGradient(
                canvas, track, std::array{SkColorSetA(color_, 0), SkColorSetA(color_, 255)});
            x = track.left() + track.width() * (SkColorGetA(color_) / 255.f);
            break;
        case Kind::PREVIEW: {
            DrawCheckerboard(canvas, track);
            SkPaint paint;
            paint.setColor(color_);
            canvas.drawRect(track, paint);
            break;
        }
        }
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setColor(0x4430444B);
    canvas.drawRRect(rounded, paint);
    if (GetState() == ElementState::FOCUS) {
        paint.setColor(0xFF285B65);
        paint.setStrokeWidth(1.5f);
        canvas.drawRoundRect(track.makeOutset(3, 3), 8, 8, paint);
    }
    if (kind_ != Kind::PREVIEW) {
        paint.setStrokeWidth(3);
        paint.setColor(0xFF243642);
        canvas.drawCircle(x, y, 5.5f, paint);
        paint.setStrokeWidth(2);
        paint.setColor(SK_ColorWHITE);
        canvas.drawCircle(x, y, 5.5f, paint);
    }
}

/**
 * @brief Handle pointer drags with the same axes and bounds as paint.
 * @param event Local pointer event.
 * @return True when a channel gesture was consumed.
 */
bool ColorPickerSurface::OnPointer(const PointerEvent& event) {
    using Type = PointerEvent::Type;
    if (!changed_ || event.type_ == Type::SCROLL || event.type_ == Type::CONTEXT_MENU) {
        return false;
    }
    if (event.type_ == Type::CANCEL) {
        return std::exchange(dragging_, false);
    }
    if (event.type_ == Type::DOWN) {
        dragging_ = true;
    }
    if (!dragging_) {
        return false;
    }
    if (event.type_ == Type::UP) {
        dragging_ = false;
    }
    const auto bounds = GetBounds();
    const auto track  = GetTrack(SkRect::MakeWH(bounds.width(), bounds.height()));
    if (!track.isEmpty()) {
        changed_(
            std::clamp((event.x_ - track.left()) / track.width(), 0.f, 1.f),
            std::clamp((track.bottom() - event.y_) / track.height(), 0.f, 1.f));
    }
    return true;
}

/**
 * @brief Adjust color values with native arrow keys.
 * @param event Portable input event.
 * @return True when a channel was adjusted.
 */
bool ColorPickerSurface::OnTextInput(const TextInputEvent& event) {
    if (!changed_ || event.type_ != TextInputEvent::Type::COMMAND) {
        return false;
    }
    const auto step = event.extend_ ? .05f : .01f;
    float      dx   = 0;
    float      dy   = 0;
    switch (event.command_) {
    case TextCommand::LEFT:  dx = -step; break;
    case TextCommand::RIGHT: dx = step; break;
    case TextCommand::DOWN:  dy = -step; break;
    case TextCommand::UP:    dy = step; break;
    default:                 return false;
    }
    const auto x = kind_ == Kind::PLANE ? hsv_[1]
                   : kind_ == Kind::HUE ? hsv_[0] / 360.f
                                        : SkColorGetA(color_) / 255.f;
    changed_(
        std::clamp(x + dx + (kind_ == Kind::PLANE ? 0.f : dy), 0.f, 1.f),
        std::clamp(hsv_[2] + dy, 0.f, 1.f));
    return true;
}

/**
 * @brief Make only interactive channel controls keyboard targets.
 * @return True for editable picker surfaces.
 */
bool ColorPickerSurface::AcceptsFocus() const noexcept {
    return kind_ != Kind::PREVIEW;
}

/**
 * @brief Refresh the focus indicator.
 * @param focused True while keyboard input targets this surface.
 */
void ColorPickerSurface::OnFocusChanged(bool focused) {
    static_cast<void>(focused);
    Invalidate();
}

/**
 * @brief Show the crosshair for a two-dimensional selection.
 * @return A platform cursor.
 */
CursorKind ColorPickerSurface::GetDefaultCursorKind() const noexcept {
    return kind_ == Kind::PLANE ? CursorKind::CROSSHAIR : CursorKind::ARROW;
}

}
