/**
 * @file caption-button.cc
 * @brief Paint compact desktop window actions on a shared physical pixel grid.
 */

#include "caption-button.h"
#include "../base/element-host.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI {

/**
 * @brief Check all dimensions before updating a live title bar.
 * @return True when the caption button layout is valid.
 */
bool CaptionButtonLayout::IsValid() const noexcept {
    return std::isfinite(StripWidth()) && std::isfinite(height_) && width_ > 0 && height_ > 0 &&
           gap_ >= 0 && icon_size_ > 0 && icon_size_ <= std::min(width_, height_) &&
           std::isfinite(radius_) && radius_ >= 0 &&
           std::abs(icon_offset_y_) <= (height_ - icon_size_) * .5f;
}

/**
 * @brief Create an unthemed system button using the standard button input path.
 * @param glyph Caption symbol.
 * @param action Window action token, or "none" for application-managed commands.
 * @param label Accessible action name.
 */
CaptionButton::CaptionButton(Glyph glyph, const char* action, const char* label) : glyph_(glyph) {
    SetAttribute("accessibility-label", label);
    SetAttribute("window-action", action);
    SetAttribute("window-drag", "false");
    SetAttribute("flex-shrink", "0");
    SetAttribute("padding", "0");
    SetAttribute("min-width", "0");
    SetAttribute("min-height", "0");
    SetAttribute("button-color", "transparent");
    SetBorderless(true);
    SetFocusable(false);
    ApplyLayout({});
    SetStateTransition(std::chrono::milliseconds(85), Easing::EaseOut());
}

/**
 * @brief Apply the target size, glyph size and hover radius to one button.
 * @param layout Layout.
 */
void CaptionButton::ApplyLayout(const CaptionButtonLayout& layout) {
    if (!layout.IsValid()) {
        return;
    }
    SetSize({layout.width_, layout.height_});
    SetIconSize(layout.icon_size_);
    SetCornerRadius(layout.radius_);
    if (icon_offset_y_ != layout.icon_offset_y_) {
        icon_offset_y_ = layout.icon_offset_y_;
        InvalidateAppearance();
    }
}

/**
 * @brief Refresh the caption without changing its hit area.
 * @param dark True for a dark title bar.
 * @param maximized Whether the restore action is available.
 */
void CaptionButton::Update(bool dark, bool maximized) {
    if (dark_ != dark) {
        dark_ = dark;
        InvalidateAppearance();
    }
    if (glyph_ == Glyph::ZOOM && restore_ != maximized) {
        restore_ = maximized;
        SetAttribute("accessibility-label", restore_ ? "Restore" : "Maximize");
        InvalidateAppearance();
    }
}

/**
 * @brief Draw the interaction surface and the centered caption mark.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param bounds Rectangle delimiting the operation.
 */
void CaptionButton::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    const bool enabled = IsEnabled();
    const bool close   = glyph_ == Glyph::CLOSE;
    const auto press   = enabled ? GetStateWeight(ElementState::PRESSED) : 0.f;
    const auto hover   = enabled ? GetStateWeight(ElementState::HOVER) : 0.f;
    const auto weight  = std::max(hover, press);
    SkPaint    paint;
    if (weight > 0) {
        if (close) {
            paint.setColor(0xffe81123);
            paint.setAlphaf(weight - .22f * press);
        } else {
            paint.setColor(dark_ ? SK_ColorWHITE : SK_ColorBLACK);
            paint.setAlphaf((dark_ ? .105f : .075f) * weight + .065f * press);
        }
        const float radius = GetCornerRadius();
        paint.setAntiAlias(radius > 0);
        canvas.drawRoundRect(bounds, radius, radius, paint);
        paint.setAntiAlias(false);
    }
    const float focus = enabled && !HasPointerFocus() ? GetStateWeight(ElementState::FOCUS) : 0.f;
    if (focus > 0 && HasActiveWindow()) {
        SkPaint ring;
        ring.setAntiAlias(true);
        ring.setStyle(SkPaint::kStroke_Style);
        ring.setStrokeWidth(1.5f);
        ring.setColor(GetWindowAppearance().accent_);
        ring.setAlphaf(focus);
        const float radius = std::max(0.f, GetCornerRadius() - 2);
        canvas.drawRoundRect(bounds.makeInset(2, 2), radius, radius, ring);
    }

    /*
     * Snap the outer ink box first. Odd stroke widths then land on half-pixel
     * centers, including when Yoga places a button at a fractional origin.
     */
    const auto matrix = canvas.getTotalMatrix();
    const bool snap = matrix.isScaleTranslate() && matrix.getScaleX() > 0 && matrix.getScaleY() > 0;
    const float scale = snap ? std::min(matrix.getScaleX(), matrix.getScaleY()) : 1.f;
    const float size  = std::min({GetIconSize(), bounds.width(), bounds.height()});
    if (size <= 0) {
        return;
    }
    const float         side    = std::max(1.f, std::round(size * scale));
    const float         line    = std::min(side, std::max(1.f, std::round(scale)));
    const float         centerY = bounds.centerY() + icon_offset_y_;
    SkAutoCanvasRestore restore(&canvas, true);
    if (snap) {
        const auto center = matrix.mapPoint({bounds.centerX(), centerY});
        canvas.resetMatrix();
        canvas.translate(std::round(center.x() - side / 2), std::round(center.y() - side / 2));
    } else {
        canvas.translate(bounds.centerX() - side / 2, centerY - side / 2);
    }
    paint.setColor(close && weight >= .5f ? SK_ColorWHITE : dark_ ? 0xffededed : 0xff242424);
    if (!enabled) {
        paint.setAlphaf(.32f);
    }
    if (glyph_ == Glyph::MINIMIZE) {
        canvas.drawRect(SkRect::MakeXYWH(0, std::round((side - line) / 2), side, line), paint);
        return;
    }

    paint.setAntiAlias(true);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(line);
    if (close) {
        /*
         * The projected half-width of a flat diagonal cap is line / (2 * sqrt(2)).
         */
        const float inset = line * .35355339f;
        canvas.drawLine(inset, inset, side - inset, side - inset, paint);
        canvas.drawLine(inset, side - inset, side - inset, inset, paint);
        return;
    }

    const auto  host   = GetElementHost();
    const auto  window = host ? host->GetWindow() : nullptr;
    const bool  zoomed = window ? window->IsWindowMaximized() : restore_;
    const float half   = line * .5f;
    const float step   = zoomed ? std::round(side * .2f) : 0.f;
    const auto  front  = SkRect::MakeLTRB(half, step + half, side - step - half, side - half);
    if (zoomed) {
        SkAutoCanvasRestore clip(&canvas, true);
        canvas.clipRect(front.makeOutset(half, half), SkClipOp::kDifference);
        canvas.drawRect(front.makeOffset(step, -step), paint);
    }
    canvas.drawRect(front, paint);
}

}
