/**
 * @file row.cc
 * @brief Bind only visible family rows. Use a readable label until the face is ready.
 */
#include "row.h"
#include "../../module/base/base.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkPaint.h"
#include <utility>

namespace XOS::Sr3d::Detail {

FontRow::FontRow(std::function<void(std::size_t)> activate) : activate_(std::move(activate)) {
    SetAttribute("flex-direction", "row");
    SetAttribute("align-items", "center");
    SetAttribute("padding-horizontal", "9");
    SetCornerRadius(5);
    fallback_->SetTextEllipsis(true);
    fallback_->SetFontSize(kHeadingSize);
    fallback_->SetAttribute("flex-grow", "1");
    fallback_->SetAttribute("margin-right", "18");
    fallback_->SetAttribute("flex-basis", "0");
    fallback_->SetTextColor(PaintTone(0xffededee, 0xff202329));
    count_->SetFontSize(kBodySize);
    count_->SetAttribute("text-align", "right");
    count_->SetAttribute("width", "23");
    AddChild(fallback_);
    AddChild(count_);
    SetStateStyle(UI::ElementState::PRESSED, {.background_ = kBluePressedFill});
}

void FontRow::Bind(
    std::size_t       index,
    const FontFamily& family,
    bool              selected,
    const FontSample* sample) {
    if (index_ != index) {
        pressed_ = false;
    }
    index_    = index;
    selected_ = selected;
    picture_  = sample ? sample->name_ : nullptr;
    width_    = sample ? sample->width_ : 0;
    fallback_->SetTextColor(selected ? SK_ColorWHITE : PaintTone(0xffededee, 0xff202329));
    fallback_->SetText(picture_ ? "" : family.name_);
    count_->SetText(std::to_string(family.faces_.size()));
    count_->SetTextColor(selected ? SK_ColorWHITE : PaintTone(0xffc1c2c9, 0xff545b66));
    SetBackground(selected ? kBlueFill : SK_ColorTRANSPARENT);
    SetStateStyle(UI::ElementState::HOVER, {.background_ = selected ? kBlueHoverFill : PaintTone(0xff34353a, 0xffe9f2ff)});
    Invalidate();
}

void FontRow::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (picture_) {
        canvas.save();
        canvas.translate(bounds.left() + 8, bounds.centerY() - kHeight * .5f);
        /*
         * Font samples are recorded by workers and shared across themes. Tint the
         * display copy so the cache remains valid across appearance changes.
         */
        if (!selected_ && CurrentPalette().light_) {
            SkPaint ink;
            ink.setColorFilter(SkColorFilters::Blend(0xff202329, SkBlendMode::kSrcIn));
            canvas.drawPicture(picture_, nullptr, &ink);
        } else {
            canvas.drawPicture(picture_);
        }
        canvas.restore();
    }
    if (!selected_) {
        return;
    }
    const float x = picture_ ? bounds.left() + 16 + width_ : bounds.right() - 48;
    const float y = bounds.centerY();
    SkPaint     paint;
    paint.setAntiAlias(true);
    paint.setColor(SK_ColorWHITE);
    paint.setStrokeWidth(1.5f);
    paint.setStrokeCap(SkPaint::kRound_Cap);
    canvas.drawLine(x, y, x + 3, y + 3, paint);
    canvas.drawLine(x + 3, y + 3, x + 10, y - 4, paint);
}

bool FontRow::OnPointer(const UI::PointerEvent& event) {
    using Type = UI::PointerEvent::Type;
    if (event.type_ == Type::CANCEL) {
        return std::exchange(pressed_, false);
    }
    if (event.type_ == Type::DOWN && event.button_ == UI::PointerEvent::Button::PRIMARY) {
        pressed_ = true;
        return true;
    }
    if (event.type_ == Type::UP && std::exchange(pressed_, false)) {
        if (ContainsLocalPoint(SkPoint::Make(event.x_, event.y_))) {
            activate_(index_);
        }
        return true;
    }
    return false;
}

}
