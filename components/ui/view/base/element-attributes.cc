/**
 * @file element-attributes.cc
 * @brief Applies shared declarative view and decoration attributes.
 */

#include "element.h"

#include "attr/attributes.h"
#include "attr/box-shadow-attributes.h"
#include "attr/layout-attributes.h"
#include "attr/transform-attributes.h"
#include "renderer/view-decoration.h"

#include <array>
#include <charconv>

namespace XOS::UI {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kNone[]       = "none";
constexpr char kAuto[]       = "auto";
constexpr char kClose[]      = "close";
constexpr char kMinimize[]   = "minimize";
constexpr char kMaximize[]   = "maximize";
constexpr char kToggleMaximize[] = "toggle-maximize";
constexpr char kRestore[]    = "restore";
constexpr char kBringToTop[] = "bring-to-top";
constexpr char kRtl[]        = "rtl";
constexpr char kLtr[]        = "ltr";
constexpr char kInherit[]    = "inherit";
constexpr char kHairline[]   = "hairline";

/**
 * @brief Declarative property names.
 */
constexpr char kAcceptFileDropAttribute[]     = "accept-file-drop";
constexpr char kEnabledAttribute[]            = "enabled";
constexpr char kDisabledAttribute[]           = "disabled";
constexpr char kFocusableAttribute[]          = "focusable";
constexpr char kZIndexAttribute[]             = "z-index";
constexpr char kAccessibilityLabelAttribute[] = "accessibility-label";
constexpr char kWindowActionAttribute[]       = "window-action";
constexpr char kOpacityAttribute[]            = "opacity";
constexpr char kTransformAttribute[]          = "transform";
constexpr char kTransformOriginAttribute[]    = "transform-origin";
constexpr char kCursorAttribute[]             = "cursor";
constexpr char kDirectionAttribute[]          = "direction";
constexpr char kIdAttribute[]                 = "id";
constexpr char kVisibleAttribute[]            = "visible";
constexpr char kWindowDragAttribute[]         = "window-drag";
constexpr char kTileCacheAttribute[]          = "tile-cache";
constexpr char kBackgroundAttribute[]         = "background";
constexpr char kBorderColorAttribute[]        = "border-color";
constexpr char kBorderWidthAttribute[]        = "border-width";
constexpr char kCornerRadiusAttribute[]       = "corner-radius";
constexpr char kBackgroundGradientAttribute[] = "background-gradient";
constexpr char kCornerRadiiAttribute[]        = "corner-radii";
constexpr char kBackdropBlurAttribute[]       = "backdrop-blur";
constexpr char kBoxShadowAttribute[]          = "box-shadow";
constexpr char kShadowAttribute[]             = "shadow";
constexpr char kClipToOutlineAttribute[]      = "clip-to-outline";

/**
 * @brief Whitespace separating the angle and colors in a gradient declaration.
 */
constexpr std::string_view kWhitespace = " \t\r\n";

/**
 * @brief Read a fixed-size list of space-separated values without allocation.
 * @tparam Size Token count required by the attribute.
 * @param value String containing the attribute values.
 * @return Tokens, or no value if the count is incorrect.
 */
template <std::size_t Size>
std::optional<std::array<std::string_view, Size>> ReadTokens(std::string_view value) {
    std::array<std::string_view, Size> tokens;
    for (auto& token : tokens) {
        const auto first = value.find_first_not_of(kWhitespace);
        if (first == std::string_view::npos) {
            return {};
        }
        value.remove_prefix(first);
        token = value.substr(0, value.find_first_of(kWhitespace));
        value.remove_prefix(token.size());
    }
    return value.find_first_not_of(kWhitespace) == std::string_view::npos ? std::optional(tokens)
                                                                          : std::nullopt;
}

/**
 * @brief Parse a gradient declaration of the form angle start-color end-color.
 * @param view Element receiving the gradient.
 * @param value Declarative value, or none to clear it.
 * @return True when the value was applied.
 */
bool SetGradient(Element& view, std::string_view value) {
    if (value == kNone) {
        view.ClearBackgroundGradient();
        return true;
    }
    const auto tokens = ReadTokens<3>(value);
    if (!tokens) {
        return false;
    }
    const auto angle = Detail::ParseNumber((*tokens)[0]);
    const auto start = Detail::ParseColor((*tokens)[1]);
    const auto end   = Detail::ParseColor((*tokens)[2]);
    return angle && start && end && view.SetBackgroundGradient(*angle, *start, *end);
}

}

/**
 * @brief Apply common attributes before delegating layout syntax to Yoga.
 * @param name Declarative property name.
 * @param value UTF-8 property token.
 * @return True if the corresponding property changed or was already valid.
 */
bool Element::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kAcceptFileDropAttribute) {
        if (const auto accepts = Detail::ParseBoolean(value)) {
            SetAcceptsFileDrop(*accepts);
            return true;
        }
        return false;
    }
    if (name == kEnabledAttribute || name == kDisabledAttribute || name == kFocusableAttribute) {
        const auto flag = Detail::ParseBoolean(value);
        if (!flag) {
            return false;
        }
        if (name == kFocusableAttribute) {
            SetFocusable(*flag);
        } else {
            SetEnabled(name == kEnabledAttribute ? *flag : !*flag);
        }
        return true;
    }
    if (const auto applied = SetStateAttribute(name, value)) {
        return *applied;
    }
    if (name == kZIndexAttribute) {
        const auto first = value.find_first_not_of(kWhitespace);
        if (first == std::string_view::npos) {
            return false;
        }
        value = value.substr(first, value.find_last_not_of(kWhitespace) - first + 1);
        if (value == kAuto) {
            SetZIndex(0);
            return true;
        }
        if (value.front() == '+') {
            value.remove_prefix(1);
            if (value.empty() || value.front() < '0' || value.front() > '9') {
                return false;
            }
        }
        std::int32_t index  = 0;
        const auto   end    = value.data() + value.size();
        const auto   result = std::from_chars(value.data(), end, index);
        if (result.ec != std::errc{} || result.ptr != end) {
            return false;
        }
        SetZIndex(index);
        return true;
    }
    if (name == kAccessibilityLabelAttribute) {
        const auto current = accessibility_label_ ? std::string_view(*accessibility_label_)
                                                  : std::string_view{};
        if (current != value) {
            accessibility_label_ = value.empty() ? nullptr : std::make_unique<std::string>(value);
            InvalidateAccessibilityTree();
        }
        return true;
    }
    if (name == kWindowActionAttribute) {
        if (value == kClose) {
            frame_action_ = WindowFrameAction::CLOSE;
        } else if (value == kMinimize) {
            frame_action_ = WindowFrameAction::MINIMIZE;
        } else if (value == kMaximize) {
            frame_action_ = WindowFrameAction::MAXIMIZE;
        } else if (value == kToggleMaximize) {
            frame_action_ = WindowFrameAction::TOGGLE_MAXIMIZE;
        } else if (value == kRestore) {
            frame_action_ = WindowFrameAction::RESTORE;
        } else if (value == kBringToTop) {
            frame_action_ = WindowFrameAction::BRING_TO_TOP;
        } else if (value == kNone) {
            frame_action_.reset();
        } else {
            return false;
        }
        return true;
    }
    if (name == kOpacityAttribute) {
        const auto opacity = Detail::ParseNumber(value);
        return opacity && SetOpacity(*opacity);
    }
    if (name == kTransformAttribute) {
        const auto matrix = Detail::ParseTransform(value);
        return matrix && SetTransform(*matrix);
    }
    if (name == kTransformOriginAttribute) {
        const auto origin = Detail::ParseTransformOrigin(value);
        return origin && SetTransformOrigin(origin->first, origin->second);
    }
    if (name == kCursorAttribute) {
        return SetCursorStyle(value);
    }
    if (name == kDirectionAttribute) {
        auto direction = YGDirectionInherit;
        if (value == kRtl) {
            direction = YGDirectionRTL;
        } else if (value == kLtr) {
            direction = YGDirectionLTR;
        } else if (value != kInherit) {
            return false;
        }
        EditLayout([direction](YGNodeRef node) { YGNodeStyleSetDirection(node, direction); });
        return true;
    }
    if (name == kIdAttribute) {
        id_ = value;
        return true;
    }
    if (const auto applied = SetDecorationAttribute(name, value)) {
        return *applied;
    }
    if (name == kVisibleAttribute) {
        if (auto visible = Detail::ParseBoolean(value)) {
            SetVisible(*visible);
            return true;
        }
        return false;
    }
    if (name == kWindowDragAttribute) {
        if (value == kAuto) {
            window_drag_.reset();
            return true;
        }
        if (const auto valueAsBool = Detail::ParseBoolean(value)) {
            SetWindowDrag(*valueAsBool);
            return true;
        }
        return false;
    }
    if (name == kTileCacheAttribute) {
        if (const auto enabled = Detail::ParseBoolean(value)) {
            SetTileCaching(*enabled);
            return true;
        }
        return false;
    }
    if (!Detail::ApplyLayoutAttribute(node_, name, value)) {
        return false;
    }
    if (YGNodeIsDirty(node_)) {
        InvalidateAppearance();
    }
    return true;
}

/**
 * @brief Set both responsive dimensions with a single layout invalidation.
 * @param width Width in logical pixels, percentage or auto.
 * @param height Height in logical pixels, percentage or auto.
 * @return True when both axis tokens were valid.
 */
bool Element::SetSize(std::string_view width, std::string_view height) {
    if (!Detail::ApplyLayoutSize(node_, width, height)) {
        return false;
    }
    if (YGNodeIsDirty(node_)) {
        InvalidateAppearance();
    }
    return true;
}

/**
 * @brief Resolve a text resource before applying a component property.
 * @param name Declarative text property.
 * @param id Resource identifier without the @string/ prefix.
 * @param arguments Named format values.
 * @return True if the active translation was applied.
 */
bool Element::SetLocalizedAttribute(
    std::string_view                      name,
    std::string_view                      id,
    const LocalizationManager::Arguments& arguments) {
    const auto text = LocalizationManager::GetInstance().Format(id, arguments);
    return text && SetAttribute(name, *text);
}

/**
 * @brief Resolve generic drawing attributes before considering widget-specific layout.
 * @param name Declarative attribute.
 * @param value Resolved value from XML, a theme or application code.
 * @return True or false for a recognized attribute, or no value when unknown.
 */
std::optional<bool> Element::SetDecorationAttribute(std::string_view name, std::string_view value) {
    if (name == kBackgroundAttribute || name == kBorderColorAttribute) {
        if (const auto color = Detail::ParseColor(value)) {
            if (name == kBorderColorAttribute) {
                return SetBorderWidth(decoration_ ? decoration_->border_width_ : 0, *color,
                                      decoration_ && decoration_->border_physical_);
            }
            SetBackground(*color);
            return true;
        }
        return false;
    }
    if (name == kBorderWidthAttribute && value == kHairline) {
        return SetPhysicalBorder(1, decoration_ ? decoration_->border_color_ : SK_ColorTRANSPARENT);
    }
    if (name == kCornerRadiusAttribute || name == kBorderWidthAttribute) {
        const auto size = Detail::ParseNumber(value);
        return size &&
               (name == kCornerRadiusAttribute
                    ? SetCornerRadius(*size)
                    : SetBorder(
                          *size, decoration_ ? decoration_->border_color_ : SK_ColorTRANSPARENT));
    }
    if (name == kBackgroundGradientAttribute) {
        return SetGradient(*this, value);
    }
    if (name == kCornerRadiiAttribute) {
        const auto tokens = ReadTokens<4>(value);
        if (!tokens) {
            return false;
        }
        std::array<float, 4> radii;
        for (std::size_t index = 0; index < radii.size(); ++index) {
            const auto radius = Detail::ParseNumber((*tokens)[index]);
            if (!radius) {
                return false;
            }
            radii[index] = *radius;
        }
        return SetCornerRadii(radii);
    }
    if (name == kBackdropBlurAttribute) {
        if (value == kNone) {
            return SetBackdropBlur(0);
        }
        const auto sigma = Detail::ParseNumber(value);
        return sigma && SetBackdropBlur(*sigma);
    }
    if (name == kBoxShadowAttribute) {
        const auto shadows = Detail::ParseBoxShadows(value);
        return shadows && SetBoxShadows(*shadows);
    }
    if (name == kShadowAttribute) {
        if (value == kNone) {
            return SetShadow(SkPoint::Make(0, 0), 0, SK_ColorTRANSPARENT);
        }
        const auto tokens = ReadTokens<4>(value);
        if (!tokens) {
            return false;
        }
        const auto x     = Detail::ParseNumber((*tokens)[0]);
        const auto y     = Detail::ParseNumber((*tokens)[1]);
        const auto sigma = Detail::ParseNumber((*tokens)[2]);
        const auto color = Detail::ParseColor((*tokens)[3]);
        return x && y && sigma && color && SetShadow(SkPoint::Make(*x, *y), *sigma, *color);
    }
    if (name == kClipToOutlineAttribute) {
        if (const auto clip = Detail::ParseBoolean(value)) {
            SetClipToOutline(*clip);
            return true;
        }
        return false;
    }
    return {};
}

}
