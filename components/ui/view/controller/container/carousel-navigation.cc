/**
 * @file carousel-navigation.cc
 * @brief Builds accessible, reusable Skia navigation for the carousel.
 */

#include "carousel.h"

#include "../../../intl/localization-manager.h"
#include "../basic/button.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Component attributes used to style the built-in chrome.
 */
constexpr char kAccessibilityLabel[] = "accessibility-label";
constexpr char kButtonColor[]        = "button-color";
constexpr char kPressedColor[]       = "pressed-color";
constexpr char kFocusRingColor[]     = "focus-ring-color";
constexpr char kIconSize[]           = "icon-size";
constexpr char kMinHeight[]          = "min-height";
constexpr char kPaddingHorizontal[]  = "padding-horizontal";
constexpr char kZero[]               = "0";
constexpr char kGlyphSize[]          = "14";
constexpr char kColorFormat[]        = "#%08X";

/**
 * @brief Standard event names for navigation.
 */
constexpr char kPointerMove[] = "pointer-move";

/**
 * @brief Localization keys and built-in fallback captions.
 */
constexpr char kPreviousKey[]    = "ui.carousel.previous";
constexpr char kNextKey[]        = "ui.carousel.next";
constexpr char kPageKey[]        = "ui.carousel.page";
constexpr char kCurrentPageKey[] = "ui.carousel.current_page";
constexpr char kPrevious[]       = "Previous slide";
constexpr char kNext[]           = "Next slide";
constexpr char kPage[]           = "Slide ";
constexpr char kCurrentPage[]    = "Current slide ";
constexpr char kIndex[]          = "index";

/**
 * @brief Logical sizes for the controls and their inset on top of the viewport.
 */
constexpr float       kInset       = 12;
constexpr float       kArrowExtent = 34;
constexpr float       kDotExtent   = 24;
constexpr float       kRailPadding = 4;
constexpr std::size_t kMaximumDots = 9;

/**
 * @brief Draws one chevron or indicator using the current navigation ink.
 */
class CarouselGlyph final : public Element {
public:

    /**
     * @brief Create a glyph. A zero direction produces an indicator.
     * @param color Color to apply.
     * @param direction Direction of traversal.
     * @param vertical True for a vertical orientation.
     * @param line Line.
     */
    CarouselGlyph(SkColor color, int direction, bool vertical, bool line)
        : color_(color), direction_(direction), vertical_(vertical), line_(line) {
    }

private:

    /**
     * @brief Draw a compact antialiased vector glyph around the center.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param bounds Rectangle delimiting the operation.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(color_);
        const auto center = SkPoint::Make(bounds.centerX(), bounds.centerY());
        if (direction_ == 0) {
            const auto extent = line_ ? (vertical_ ? SkSize::Make(3, 12) : SkSize::Make(12, 3))
                                      : SkSize::Make(6, 6);
            canvas.drawRoundRect(
                SkRect::MakeXYWH(
                    center.x() - extent.width() / 2,
                    center.y() - extent.height() / 2,
                    extent.width(),
                    extent.height()),
                extent.width() / 2,
                extent.height() / 2,
                paint);
            return;
        }
        const auto point = [&](float x, float y) {
            return vertical_ ? SkPoint::Make(center.x() + y, center.y() + direction_ * x)
                             : SkPoint::Make(center.x() + direction_ * x, center.y() + y);
        };
        SkPathBuilder path;
        path.moveTo(point(-2, -4));
        path.lineTo(point(2, 0));
        path.lineTo(point(-2, 4));
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(1.7f);
        paint.setStrokeCap(SkPaint::kRound_Cap);
        paint.setStrokeJoin(SkPaint::kRound_Join);
        canvas.drawPath(path.detach(), paint);
    }

    /**
     * @brief Glyph foreground in sRGB.
     */
    SkColor color_;

    /**
     * @brief Chevron sign or zero for an indicator.
     */
    int direction_;

    /**
     * @brief Draw the glyph along the vertical axis.
     */
    bool vertical_;

    /**
     * @brief Use an elongated indicator instead of a circle.
     */
    bool line_;
};

/**
 * @brief Apply a themeable paint color through the shared Button attributes.
 * @param button Button for color.
 * @param property Property for color.
 * @param color Color to apply.
 */
void SetColor(Button& button, std::string_view property, SkColor color) {
    char text[10]{};
    std::snprintf(text, sizeof(text), kColorFormat, static_cast<unsigned>(color));
    button.SetAttribute(property, text);
}

/**
 * @brief Place a compact navigation node without making the surrounding slide area hittable.
 * @param element Element receiving the operation.
 * @param x Horizontal coordinate.
 * @param y Vertical coordinate.
 * @param width Horizontal extent in the target coordinate space.
 * @param height Vertical extent in the target coordinate space.
 */
void Place(Element& element, float x, float y, float width, float height) {
    element.EditLayout([&](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeLeft, 0);
        YGNodeStyleSetPosition(node, YGEdgeTop, 0);
        YGNodeStyleSetWidth(node, width);
        YGNodeStyleSetHeight(node, height);
    });
    static_cast<void>(element.SetTransform(SkMatrix::Translate(x, y)));
}

/**
 * @brief Compute a usable edge inset at both compact and full viewport sizes.
 * @param viewport Visible portion of the content.
 * @return Inner bounds after applying the requested spacing.
 */
float Inset(const SkRect& viewport) noexcept {
    return std::clamp(std::min(viewport.width(), viewport.height()) * .09f, 6.f, kInset);
}

/**
 * @brief Place arrow targets on opposite edges while preserving a compact hit area.
 * @param viewport Visible portion of the content.
 * @param vertical True for a vertical orientation.
 * @return Destination rectangle for the arrow glyph.
 */
std::array<SkRect, 2> ArrowBounds(const SkRect& viewport, bool vertical) noexcept {
    const float width  = viewport.width();
    const float height = viewport.height();
    const auto  inset  = Inset(viewport);
    const float main   = vertical ? height : width;
    const float cross  = vertical ? width : height;
    const float extent = std::min({kArrowExtent, (main - 2 * inset - 6) / 2, cross - 2 * inset});
    if (extent < 24) {
        return {};
    }
    const auto  origin = SkPoint::Make(viewport.x(), viewport.y());
    const float center = (cross - extent) / 2;
    const auto  make   = [&](float position) {
        return SkRect::MakeXYWH(
            origin.x() + (vertical ? center : position),
            origin.y() + (vertical ? position : center),
            extent,
            extent);
    };
    return {make(inset), make(main - inset - extent)};
}

/**
 * @brief Place the indicator rail on its configured edge, avoiding same-edge arrows.
 * @param viewport Visible portion of the content.
 * @param placement Placement.
 * @param count Number of entries in the range.
 * @param vertical True for a vertical orientation.
 * @param arrowExtent Arrow extent.
 * @return Bounds of the dot bounds in the active coordinate space.
 */
SkRect DotBounds(
    const SkRect&        viewport,
    CarouselDotPlacement placement,
    std::size_t          count,
    bool                 vertical,
    float                arrowExtent) noexcept {
    const bool side =
        placement == CarouselDotPlacement::LEFT || placement == CarouselDotPlacement::RIGHT;
    const float extent    = count * kDotExtent + 2 * kRailPadding;
    const float thickness = kDotExtent + 2 * kRailPadding;
    const float inset =
        Inset(viewport) + (side != vertical && arrowExtent > 0 ? arrowExtent + 6 : 0);
    const float x = !side ? (viewport.width() - extent) / 2
                    : placement == CarouselDotPlacement::LEFT
                        ? inset
                        : viewport.width() - inset - thickness;
    const float y = side ? (viewport.height() - extent) / 2
                    : placement == CarouselDotPlacement::TOP
                        ? inset
                        : viewport.height() - inset - thickness;
    return SkRect::MakeXYWH(
        viewport.x() + x, viewport.y() + y, side ? thickness : extent, side ? extent : thickness);
}

/**
 * @brief Calculate a soft hover fill that retains the glyph's contrast.
 * @param fill Fill.
 * @param ink Foreground color for drawing.
 * @param amount Amount.
 * @return Color used for selection feedback.
 */
SkColor Highlight(SkColor fill, SkColor ink, unsigned amount) {
    if (SkColorGetA(fill) == 0) {
        return SkColorSetA(ink, amount);
    }
    const auto tint = [amount](unsigned base, unsigned target) {
        return (base * (255 - amount) + target * amount + 127) / 255;
    };
    return SkColorSetARGB(
        std::max(192u, SkColorGetA(fill)),
        tint(SkColorGetR(fill), SkColorGetR(ink)),
        tint(SkColorGetG(fill), SkColorGetG(ink)),
        tint(SkColorGetB(fill), SkColorGetB(ink)));
}

}

/**
 * @brief Place the edge arrows and a compact rail without taking slide layout space.
 */
void Carousel::LayoutNavigation() {
    const bool vertical = options_.direction_ == CarouselDirection::VERTICAL;
    const auto arrows   = ArrowBounds(viewport_, vertical);
    Place(*previous_button_, arrows[0].x(), arrows[0].y(), arrows[0].width(), arrows[0].height());
    Place(*next_button_, arrows[1].x(), arrows[1].y(), arrows[1].width(), arrows[1].height());
    static_cast<void>(previous_button_->SetCornerRadius(arrows[0].width() / 2));
    static_cast<void>(next_button_->SetCornerRadius(arrows[1].width() / 2));
    const auto edge = options_.dot_placement_;
    const bool side = edge == CarouselDotPlacement::LEFT || edge == CarouselDotPlacement::RIGHT;
    dots_->EditLayout([side](YGNodeRef node) {
        YGNodeStyleSetFlexDirection(node, side ? YGFlexDirectionColumn : YGFlexDirectionRow);
        YGNodeStyleSetPadding(node, YGEdgeAll, kRailPadding);
        YGNodeStyleSetAlignItems(node, YGAlignCenter);
    });
    const auto rail = DotBounds(
        viewport_,
        edge,
        dots_->GetChildren().size(),
        vertical,
        previous_button_->IsVisible() ? arrows[0].width() : 0);
    Place(*dots_, rail.x(), rail.y(), rail.width(), rail.height());
}

/**
 * @brief Present the closest indicators and maintain native accessible button targets.
 * @param restyle Restyle.
 */
void Carousel::RefreshNavigation(bool restyle) {
    const auto count    = LastIndex() + 1;
    const auto index    = current_.value_or(0);
    const bool vertical = options_.direction_ == CarouselDirection::VERTICAL;
    const auto dotEdge  = options_.dot_placement_;
    const bool dotsVertical =
        dotEdge == CarouselDotPlacement::LEFT || dotEdge == CarouselDotPlacement::RIGHT;
    const auto  axis         = dotsVertical ? viewport_.height() : viewport_.width();
    const auto  visibleCount = static_cast<std::size_t>(std::clamp(
        std::floor((axis - 2 * (Inset(viewport_) + kRailPadding)) / kDotExtent),
        0.f,
        static_cast<float>(kMaximumDots)));
    const auto  arrowBounds  = ArrowBounds(viewport_, vertical);
    const bool  arrows       = options_.show_arrows_ && count > 1 && !arrowBounds[0].isEmpty();
    std::size_t dots         = options_.show_dots_ && count > 1 ? std::min(count, visibleCount) : 0;
    const auto  rail =
        DotBounds(viewport_, dotEdge, dots, vertical, arrows ? arrowBounds[0].width() : 0);
    if (!viewport_.contains(rail) || (arrows && (SkRect::Intersects(rail, arrowBounds[0]) ||
                                                 SkRect::Intersects(rail, arrowBounds[1])))) {
        dots = 0;
    }
    const auto first         = std::min(index > dots / 2 ? index - dots / 2 : 0, count - dots);
    const auto previousFirst = std::exchange(first_dot_, first);
    const auto previousSelected =
        std::exchange(selected_dot_, dots ? std::optional(index - first) : std::nullopt);
    const auto owner = weak_from_this();
    const auto style = [&](Button& button, SkColor fill, float radius) {
        button.SetAttribute(kIconSize, kGlyphSize);
        button.SetAttribute(kPaddingHorizontal, kZero);
        button.SetAttribute(kMinHeight, kZero);
        static_cast<void>(button.SetCornerRadius(radius));
        SetColor(button, kButtonColor, fill);
        SetColor(button, kPressedColor, Highlight(fill, options_.navigation_color_, 54));
        SetColor(button, kFocusRingColor, options_.navigation_color_);
        ElementStateStyle hover;
        hover.background_ = Highlight(fill, options_.navigation_color_, 28);
        static_cast<void>(button.SetStateStyle(ElementState::HOVER, hover));
    };

    const bool arrowsChanged = previous_button_->IsVisible() != arrows;
    auto&      strings       = LocalizationManager::GetInstance();
    for (const int direction : {-1, 1}) {
        auto&      button  = direction < 0 ? *previous_button_ : *next_button_;
        const bool initial = !button.IsVisible();
        button.SetVisible(arrows);
        button.SetEnabled(Adjacent(direction).has_value());
        if (arrows && (restyle || initial)) {
            style(button, options_.navigation_background_, arrowBounds[0].width() / 2);
            button.SetIconView(
                std::make_unique<CarouselGlyph>(
                    options_.navigation_color_, direction, vertical, false));
            button.SetAttribute(
                kAccessibilityLabel,
                strings.Format(direction < 0 ? kPreviousKey : kNextKey)
                    .value_or(direction < 0 ? kPrevious : kNext));
            button.SetOnClick([owner, direction] {
                if (const auto retained = owner.lock()) {
                    auto& carousel = static_cast<Carousel&>(*retained);
                    static_cast<void>(direction < 0 ? carousel.Prev() : carousel.Next());
                }
            });
        }
    }
    dots_->SetVisible(dots != 0);
    dots_->SetBackground(options_.navigation_background_);
    static_cast<void>(dots_->SetCornerRadius(15));
    const bool geometryChanged = dots_->GetChildren().size() != dots;
    while (dots_->GetChildren().size() > dots) {
        static_cast<void>(dots_->RemoveChild(*dots_->GetChildren().back()));
    }
    for (std::size_t slot = 0; slot < dots; ++slot) {
        auto       button  = slot < dots_->GetChildren().size()
                                 ? std::static_pointer_cast<Button>(dots_->GetChildren()[slot])
                                 : nullptr;
        const bool created = !button;
        if (created) {
            button = std::make_shared<Button>();
            static_cast<void>(button->SetSize(SkSize::Make(kDotExtent, kDotExtent)));
            const auto select = [owner, slot](bool hover) {
                if (const auto retained = owner.lock()) {
                    auto& carousel = static_cast<Carousel&>(*retained);
                    if (carousel.dots_->IsVisible() &&
                        slot < carousel.dots_->GetChildren().size() &&
                        (!hover || carousel.options_.hover_dots_) &&
                        carousel.current_ != carousel.first_dot_ + slot) {
                        static_cast<void>(carousel.To(carousel.first_dot_ + slot));
                    }
                }
            };
            button->AddEventListener(
                kPointerMove, EventPhase::TARGET, [select](ViewEvent&) { select(true); });
            button->SetOnClick([select] { select(false); });
            dots_->AddChild(button);
        }
        if (created || restyle) {
            style(*button, SK_ColorTRANSPARENT, kDotExtent / 2);
        }
        const bool selected     = selected_dot_ == slot;
        const bool stateChanged = selected != (previousSelected == slot);
        if (created || restyle || stateChanged) {
            button->SetIconView(
                std::make_unique<CarouselGlyph>(
                    selected ? options_.navigation_color_ : options_.indicator_color_,
                    0,
                    dotsVertical,
                    options_.line_dots_));
        }
        if (created || restyle || stateChanged || previousFirst != first) {
            const auto number = std::to_string(first + slot + 1);
            button->SetAttribute(
                kAccessibilityLabel,
                strings
                    .Format(
                        selected ? kCurrentPageKey : kPageKey,
                        {
                            {kIndex, number}
            })
                    .value_or((selected ? kCurrentPage : kPage) + number));
        }
    }
    if (geometryChanged || arrowsChanged || restyle) {
        LayoutNavigation();
    }
}

}
