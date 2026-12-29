/**
 * @file carousel-attributes.cc
 * @brief Maps declarative carousel properties to the native configuration.
 */

#include "carousel.h"

#include "../../attr/attributes.h"

#include <charconv>

namespace XOS::UI {
namespace {

/**
 * @brief Attributes and tokens supported by the carousel's XML and theme surface.
 */
constexpr std::string_view kIndex        = "current-index";
constexpr std::string_view kDefaultIndex = "default-index";
constexpr std::string_view kDirection    = "direction";
constexpr std::string_view kEffect       = "effect";
constexpr std::string_view kPlacement    = "dot-placement";
constexpr std::string_view kDotType      = "dot-type";
constexpr std::string_view kTrigger      = "trigger";
constexpr std::string_view kDuration     = "transition-duration";
constexpr std::string_view kInterval     = "interval";
constexpr std::string_view kSlides       = "slides-per-view";
constexpr std::string_view kGap          = "space-between";
constexpr std::string_view kMilliseconds = "ms";
constexpr std::string_view kHorizontal   = "horizontal";
constexpr std::string_view kVertical     = "vertical";
constexpr std::string_view kSlide        = "slide";
constexpr std::string_view kFade         = "fade";
constexpr std::string_view kCard         = "card";
constexpr std::string_view kTop          = "top";
constexpr std::string_view kBottom       = "bottom";
constexpr std::string_view kLeft         = "left";
constexpr std::string_view kRight        = "right";
constexpr std::string_view kDot          = "dot";
constexpr std::string_view kLine         = "line";
constexpr std::string_view kClick        = "click";
constexpr std::string_view kHover        = "hover";

/**
 * @brief Boolean options with the corresponding XML attribute.
 */
constexpr std::pair<std::string_view, bool CarouselOptions::*> kFlags[]{
    {           "loop",            &CarouselOptions::loop_},
    {       "autoplay",        &CarouselOptions::autoplay_},
    {      "draggable",       &CarouselOptions::draggable_},
    {       "keyboard",        &CarouselOptions::keyboard_},
    {     "mousewheel",      &CarouselOptions::mousewheel_},
    {     "show-arrow",     &CarouselOptions::show_arrows_},
    {      "show-dots",       &CarouselOptions::show_dots_},
    {"centered-slides", &CarouselOptions::centered_slides_},
};

/**
 * @brief Themeable colors on the chrome that overlays slide content.
 */
constexpr std::pair<std::string_view, SkColor CarouselOptions::*> kColors[]{
    {"navigation-background", &CarouselOptions::navigation_background_},
    {     "navigation-color",      &CarouselOptions::navigation_color_},
    {      "indicator-color",       &CarouselOptions::indicator_color_},
};

/**
 * @brief Read an integer without accepting a truncated or overflowing token.
 * @param value Input text to decode.
 * @return The matching value, or no value if unavailable.
 */
template <class Integer>
std::optional<Integer> ParseInteger(std::string_view value) {
    if (value.empty()) {
        return {};
    }
    Integer    number{};
    const auto end    = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, number);
    return result.ec == std::errc{} && result.ptr == end ? std::optional(number) : std::nullopt;
}

}

/**
 * @brief Configure the carousel through the same validated API used by C++ applications.
 * @param name Attribute name from the layout declaration.
 * @param value New property value.
 * @return True if the property was recognized and accepted.
 */
bool Carousel::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kIndex || name == kDefaultIndex) {
        const auto index = ParseInteger<std::size_t>(value);
        return index && To(*index, name == kIndex);
    }
    auto options = options_;
    for (const auto& [property, member] : kFlags) {
        if (name == property) {
            const auto parsed = Detail::ParseBoolean(value);
            if (!parsed) {
                return false;
            }
            options.*member = *parsed;
            return SetOptions(options);
        }
    }
    for (const auto& [property, member] : kColors) {
        if (name == property) {
            const auto parsed = Detail::ParseColor(value);
            if (!parsed) {
                return false;
            }
            options.*member = *parsed;
            return SetOptions(options);
        }
    }
    if (name == kDirection && (value == kVertical || value == kHorizontal)) {
        options.direction_ =
            value == kVertical ? CarouselDirection::VERTICAL : CarouselDirection::HORIZONTAL;
    } else if (name == kEffect && (value == kSlide || value == kFade || value == kCard)) {
        options.effect_ = value == kFade   ? CarouselEffect::FADE
                          : value == kCard ? CarouselEffect::CARD
                                           : CarouselEffect::SLIDE;
    } else if (
        name == kPlacement &&
        (value == kTop || value == kBottom || value == kLeft || value == kRight)) {
        options.dot_placement_ = value == kTop     ? CarouselDotPlacement::TOP
                                 : value == kLeft  ? CarouselDotPlacement::LEFT
                                 : value == kRight ? CarouselDotPlacement::RIGHT
                                                   : CarouselDotPlacement::BOTTOM;
    } else if (name == kDotType && (value == kDot || value == kLine)) {
        options.line_dots_ = value == kLine;
    } else if (name == kTrigger && (value == kClick || value == kHover)) {
        options.hover_dots_ = value == kHover;
    } else if (name == kDuration || name == kInterval) {
        if (value.ends_with(kMilliseconds)) {
            value.remove_suffix(kMilliseconds.size());
        }
        const auto parsed = ParseInteger<std::chrono::milliseconds::rep>(value);
        if (!parsed) {
            return false;
        }
        (name == kDuration ? options.duration_ : options.interval_) =
            std::chrono::milliseconds(*parsed);
    } else if (name == kSlides || name == kGap) {
        const auto parsed = Detail::ParseNumber(value);
        if (!parsed) {
            return false;
        }
        (name == kSlides ? options.slides_per_view_ : options.space_between_) = *parsed;
    } else if (name == kEffect || name == kPlacement || name == kDotType || name == kTrigger) {
        return false;
    } else {
        return ElementGroup::SetAttribute(name, value);
    }
    return SetOptions(options);
}

}
