/**
 * @file color-picker-surface.cc
 * @brief Draws native color gradients and maps pointer and keyboard input to HSV.
 */

#include "color-picker-surface.h"

#include "platform/text-input-event.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkTileMode.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkShader.h"
#if __has_include("include/effects/SkGradient.h")
#include "include/effects/SkGradient.h"
#else
#include "include/effects/SkGradientShader.h"
#endif

#include <algorithm>
#include <cmath>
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
    paint.setDither(true);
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
 * @brief Build one periodically sampled foreground mask for the alpha grid.
 * @param color Ink for alternating cells.
 * @return Immutable shader or null when a tile cannot be allocated.
 */
sk_sp<SkShader> MakeCheckerShader(SkColor color) {
    SkBitmap tile;
    if (!tile.tryAllocPixels(SkImageInfo::MakeN32Premul(2, 2, SkColorSpace::MakeSRGB()))) {
        return {};
    }
    tile.eraseColor(SK_ColorTRANSPARENT);
    tile.erase(color, SkIRect::MakeXYWH(0, 0, 1, 1));
    tile.erase(color, SkIRect::MakeXYWH(1, 1, 1, 1));
    tile.setImmutable();
    const auto image = SkImages::RasterFromBitmap(tile);
    return image ? image->makeShader(SkTileMode::kRepeat, SkTileMode::kRepeat,
                                     SkSamplingOptions(), SkMatrix::Scale(4, 4)) : nullptr;
}

/**
 * @brief Paint a small checkerboard under transparent colors.
 * @param canvas Destination clipped to the shape.
 * @param bounds Logical checkerboard extent.
 * @param dark True for the dark appearance.
 */
void DrawCheckerboard(SkCanvas& canvas, SkRect bounds, bool dark) {
    constexpr float kCell = 4;
    SkPaint         paint;
    paint.setColor(dark ? 0xFF56575B : SK_ColorWHITE);
    canvas.drawRect(bounds, paint);
    static const auto lightMask = MakeCheckerShader(0xFFDDDFE3);
    static const auto darkMask = MakeCheckerShader(0xFF3D3E42);
    if (const auto& mask = dark ? darkMask : lightMask) {
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.translate(bounds.left(), bounds.top());
        paint.setColor(SK_ColorWHITE);
        paint.setShader(mask);
        canvas.drawRect(SkRect::MakeWH(bounds.width(), bounds.height()), paint);
        return;
    }
    paint.setColor(dark ? 0xFF3D3E42 : 0xFFDDDFE3);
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
    : Element(true, false), kind_(kind), changed_(std::move(changed)) {
}

/**
 * @brief Refresh the displayed marker only when its model changes.
 * @param hsv Hue, saturation and value.
 * @param color ARGB preview.
 */
void ColorPickerSurface::SetChannels(const std::array<float, 3>& hsv, SkColor color) noexcept {
    // Ignore unrelated channel updates so dragging does not invalidate every gradient.
    const bool repaint = kind_ == Kind::PLANE ? hsv_ != hsv
                         : kind_ == Kind::HUE ? hsv_[0] != hsv[0]
                                              : color_ != color;
    hsv_               = hsv;
    color_             = color;
    if (repaint) {
        Invalidate();
    }
}

/**
 * @brief Repaint the picker artwork if its window changes appearance.
 * @param appearance New window appearance.
 */
void ColorPickerSurface::SetAppearance(WindowAppearance appearance) noexcept {
    if (appearance_ != appearance) {
        appearance_ = appearance;
        Invalidate();
    }
}

/**
 * @brief Save the color used by the before-and-after preview.
 * @param color Initial ARGB value.
 */
void ColorPickerSurface::SetOriginalColor(SkColor color) noexcept {
    if (original_ != color) {
        original_ = color;
        Invalidate();
    }
}

/**
 * @brief Keep the full marker inside the control at the ends of the track.
 * @param bounds Control's local extent.
 * @return Interactive track.
 */
SkRect ColorPickerSurface::GetTrack(const SkRect& bounds) const noexcept {
    if (kind_ == Kind::PREVIEW) {
        return bounds.makeInset(.5f, .5f);
    }
    return bounds.makeInset(8, kind_ == Kind::PLANE ? 8 : 7);
}

/**
 * @brief Keep the color plane fixed and mirror linear values in RTL layouts.
 * @return True for a right-to-left linear strip.
 */
bool ColorPickerSurface::IsReversed() const noexcept {
    return kind_ != Kind::PLANE && GetWritingDirection() == YGDirectionRTL;
}

/**
 * @brief Convert the selected channel values into a local marker position.
 * @param track Drawing and hit-test rectangle.
 * @return Local marker center.
 */
SkPoint ColorPickerSurface::GetMarker(const SkRect& track) const noexcept {
    if (kind_ == Kind::PLANE) {
        return {track.left() + track.width() * hsv_[1], track.bottom() - track.height() * hsv_[2]};
    }
    const auto fraction = kind_ == Kind::HUE ? hsv_[0] / 360.f : SkColorGetA(color_) / 255.f;
    return {
        track.left() + track.width() * (IsReversed() ? 1.f - fraction : fraction), track.centerY()};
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
    const float radius  = kind_ == Kind::PLANE ? 11.f : 5.f;
    const auto  rounded = SkRRect::MakeRectXY(track, radius, radius);
    {
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clipRRect(rounded, true);
        switch (kind_) {
        case Kind::PLANE: {
            const float hue[]{hsv_[0] == 360.f ? 0.f : hsv_[0], 1, 1};
            DrawGradient(canvas, track, std::array{SK_ColorWHITE, SkHSVToColor(hue)});
            DrawGradient(canvas, track, std::array{SK_ColorTRANSPARENT, SK_ColorBLACK}, true);
            break;
        }
        case Kind::HUE: {
            std::array colors{
                SK_ColorRED,
                SK_ColorYELLOW,
                SK_ColorGREEN,
                SK_ColorCYAN,
                SK_ColorBLUE,
                SK_ColorMAGENTA,
                SK_ColorRED};
            if (IsReversed()) {
                std::ranges::reverse(colors);
            }
            DrawGradient(canvas, track, colors);
            break;
        }
        case Kind::OPACITY: {
            DrawCheckerboard(canvas, track, appearance_.dark_);
            const auto transparent = SkColorSetA(color_, 0);
            const auto opaque      = SkColorSetA(color_, 255);
            DrawGradient(
                canvas,
                track,
                IsReversed() ? std::array{opaque, transparent} : std::array{transparent, opaque});
            break;
        }
        case Kind::PREVIEW: {
            DrawCheckerboard(canvas, track, appearance_.dark_);
            const bool reversed = IsReversed();
            SkPaint    paint;
            paint.setColor(reversed ? color_ : original_);
            canvas.drawRect(
                SkRect::MakeLTRB(track.left(), track.top(), track.centerX(), track.bottom()),
                paint);
            paint.setColor(reversed ? original_ : color_);
            canvas.drawRect(
                SkRect::MakeLTRB(track.centerX(), track.top(), track.right(), track.bottom()),
                paint);
            paint.setColor(0x55747480);
            canvas.drawLine(track.centerX(), track.top(), track.centerX(), track.bottom(), paint);
            break;
        }
        }
    }

    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(1);
    paint.setColor(appearance_.dark_ ? 0x54FFFFFF : 0x300B1427);
    if (appearance_.increased_contrast_) {
        paint.setColor(appearance_.dark_ ? 0xB0FFFFFF : 0xA0000000);
    }
    canvas.drawRRect(rounded, paint);
    if (kind_ == Kind::PREVIEW) {
        return;
    }

    if (HasActiveKeyboardFocus()) {
        const auto focus = track.makeOutset(3, 3);
        paint.setStrokeWidth(5);
        paint.setColor(SkColorSetA(appearance_.accent_, 55));
        canvas.drawRoundRect(focus, radius + 3, radius + 3, paint);
        paint.setStrokeWidth(appearance_.increased_contrast_ ? 2 : 1);
        paint.setColor(appearance_.accent_);
        canvas.drawRoundRect(focus, radius + 3, radius + 3, paint);
    }

    const auto marker = GetMarker(track);
    if (kind_ == Kind::PLANE) {
        paint.setStrokeWidth(3.25f);
        paint.setColor(0xC0000000);
        canvas.drawCircle(marker.x(), marker.y(), 5.6f, paint);
        paint.setStrokeWidth(dragging_ || marker_hovered_ ? 2.5f : 2.f);
        paint.setColor(SK_ColorWHITE);
        canvas.drawCircle(marker.x(), marker.y(), 5.6f, paint);
        return;
    }

    // Capsule thumbs retain contrast against every part of the saturated track.
    const auto thumb = SkRect::MakeXYWH(marker.x() - 4, marker.y() - 7, 8, 14);
    paint.setStyle(SkPaint::kFill_Style);
    paint.setColor(0x45000000);
    canvas.drawRoundRect(thumb.makeOutset(.5f, .5f).makeOffset(0, 1), 4, 4, paint);
    paint.setColor(dragging_ ? 0xFFE3E7ED : marker_hovered_ ? SK_ColorWHITE : 0xFFF9FAFC);
    canvas.drawRoundRect(thumb, 4, 4, paint);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(.75f);
    paint.setColor(0x65000000);
    canvas.drawRoundRect(thumb, 4, 4, paint);
}

/**
 * @brief Handle pointer drags with stable grabs and direction-aware endpoints.
 * @param event Local pointer event.
 * @return True when a channel gesture was consumed.
 */
bool ColorPickerSurface::OnPointer(const PointerEvent& event) {
    using Type = PointerEvent::Type;
    if (!changed_ || event.type_ == Type::SCROLL || event.type_ == Type::CONTEXT_MENU) {
        return false;
    }
    if (event.type_ == Type::CANCEL) {
        const bool captured = std::exchange(dragging_, false);
        marker_hovered_     = false;
        Invalidate();
        return captured;
    }
    const auto bounds = GetBounds();
    const auto track  = GetTrack(SkRect::MakeWH(bounds.width(), bounds.height()));
    if (track.isEmpty()) {
        return false;
    }
    const auto marker = GetMarker(track);
    const bool insideMarker =
        std::abs(event.x_ - marker.x()) <= 6 && std::abs(event.y_ - marker.y()) <= 8;
    if (marker_hovered_ != insideMarker) {
        marker_hovered_ = insideMarker;
        Invalidate();
    }
    if (event.type_ == Type::DOWN) {
        dragging_ = true;
        grab_offset_ =
            insideMarker ? SkPoint::Make(event.x_, event.y_) - marker : SkPoint::Make(0, 0);
        Invalidate();
        if (insideMarker) {
            return true;
        }
    }
    if (!dragging_) {
        return false;
    }
    if (event.type_ == Type::UP) {
        dragging_ = false;
        Invalidate();
    }
    const auto x =
        std::clamp((event.x_ - grab_offset_.x() - track.left()) / track.width(), 0.f, 1.f);
    const auto y =
        std::clamp((track.bottom() - event.y_ + grab_offset_.y()) / track.height(), 0.f, 1.f);
    changed_(IsReversed() ? 1.f - x : x, y);
    return true;
}

/**
 * @brief Clear marker hover when leaving its containing view.
 */
void ColorPickerSurface::OnPointerLeave() noexcept {
    if (std::exchange(marker_hovered_, false)) {
        Invalidate();
    }
}

/**
 * @brief Adjust color values with arrows or jump to a channel's endpoints.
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
    case TextCommand::HOME:  changed_(0, hsv_[2]); return true;
    case TextCommand::END:   changed_(1, hsv_[2]); return true;
    default:                 return false;
    }
    const auto x = kind_ == Kind::PLANE ? hsv_[1]
                   : kind_ == Kind::HUE ? hsv_[0] / 360.f
                                        : SkColorGetA(color_) / 255.f;
    changed_(
        std::clamp(x + (IsReversed() ? -dx : dx) + (kind_ == Kind::PLANE ? 0.f : dy), 0.f, 1.f),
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
    if (kind_ == Kind::PLANE) {
        return CursorKind::CROSSHAIR;
    }
    return kind_ == Kind::PREVIEW ? CursorKind::AUTO : CursorKind::GRAB;
}

/**
 * @brief Keep the selection cursor through a captured color gesture.
 * @param position Unused pointer position in local logical pixels.
 * @param captured True when this surface owns the pointer.
 * @return The crosshair, the channel's hand, or AUTO when the gesture has ended.
 */
CursorKind ColorPickerSurface::GetDefaultCursorKindAt(SkPoint position, bool captured)
    const noexcept {
    static_cast<void>(position);
    if (captured) {
        if (!dragging_) {
            return CursorKind::AUTO;
        }
        return kind_ == Kind::PLANE ? CursorKind::CROSSHAIR : CursorKind::GRABBING;
    }
    return GetDefaultCursorKind();
}

}
