/**
 * @file element-state.cc
 * @brief Applies shared interaction state and its paint overrides.
 */

#include "element.h"

#include "element-host.h"
#include "../../attr/attributes.h"

namespace XOS::UI {

/**
 * @brief Change local input eligibility and retire input to newly disabled descendants.
 * @param enabled True to allow interaction in an enabled ancestor branch.
 */
void Element::SetEnabled(bool enabled) {
    if (enabled_ != enabled) {
        enabled_ = enabled;
        RefreshEnabled(!parent_ || parent_->IsEnabled());
        InvalidateAccessibilityTree();
        Invalidate();
        auto* root = this;
        while (root->parent_) {
            root = root->parent_;
        }
        if (auto* host = root->host_) {
            host->shared_from_this()->RetireDisabledInput();
        }
    }
}

/**
 * @brief Read effective, inherited input eligibility.
 * @return True for an enabled branch.
 */
bool Element::IsEnabled() const noexcept {
    return effective_enabled_;
}

/**
 * @brief Refresh inherited state where a branch actually changes.
 * @param parentEnabled Effective state of the attached parent, or true for a root.
 */
void Element::RefreshEnabled(bool parentEnabled) noexcept {
    const bool enabled = enabled_ && parentEnabled;
    if (effective_enabled_ != enabled) {
        effective_enabled_ = enabled;
        ++paint_revision_;
        for (const auto& child : ReadChildren()) {
            child->RefreshEnabled(enabled);
        }
    }
}

/**
 * @brief Configure keyboard focus eligibility for a plain element.
 * @param focusable True to accept focus.
 */
void Element::SetFocusable(bool focusable) noexcept {
    if (focusable_ != focusable) {
        focusable_ = focusable;
        Invalidate();
    }
}

/**
 * @brief Honor explicit focus eligibility before consulting control defaults.
 * @return True when the element may receive keyboard focus.
 */
bool Element::CanReceiveFocus() const noexcept {
    return IsEnabled() && (focusable_ ? *focusable_ : AcceptsFocus());
}

/**
 * @brief Resolve the element's current visual state.
 * @return Disabled, focus, hover or normal, in precedence order.
 */
ElementState Element::GetState() const noexcept {
    if (!IsEnabled()) {
        return ElementState::DISABLED;
    }
    if (interaction_focused_) {
        return ElementState::FOCUS;
    }
    return hovered_ ? ElementState::HOVER : ElementState::NORMAL;
}

/**
 * @brief Read the current fill override.
 * @return State fill, normal fill override, or no override.
 */
std::optional<SkColor> Element::GetStateBackground() const noexcept {
    return GetStateValue(&ElementStateStyle::background_);
}

/**
 * @brief Read the opacity used during compositing.
 * @return Fraction from zero to one.
 */
float Element::GetOpacity() const noexcept {
    return GetStateValue(&ElementStateStyle::opacity_).value_or(opacity_);
}

/**
 * @brief Install a validated paint override for one state.
 * @param state Interaction state.
 * @param style Paint overrides to copy.
 * @return True when both the state and opacity are valid.
 */
bool Element::SetStateStyle(ElementState state, const ElementStateStyle& style) {
    const auto index = static_cast<std::size_t>(state);
    if (index > static_cast<std::size_t>(ElementState::DISABLED) ||
        (style.opacity_ && !(*style.opacity_ >= 0 && *style.opacity_ <= 1))) {
        return false;
    }
    if (!state_styles_) {
        state_styles_ = std::make_unique<std::array<ElementStateStyle, 4>>();
    }
    (*state_styles_)[index] = style;
    Invalidate();
    return true;
}

/**
 * @brief Parse a state-qualified background, border color or opacity.
 * @param name Complete XML attribute name.
 * @param value Declarative paint value.
 * @return Application result, or no value when the attribute belongs to another property.
 */
std::optional<bool> Element::SetStateAttribute(std::string_view name, std::string_view value) {
    const auto dash = name.find('-');
    if (dash == std::string_view::npos) {
        return {};
    }
    constexpr std::array<std::string_view, 4> names{"normal", "hover", "focus", "disabled"};
    for (std::size_t index = 0; index < names.size(); ++index) {
        if (name.substr(0, dash) != names[index]) {
            continue;
        }
        const auto property = name.substr(dash + 1);
        auto       style    = state_styles_ ? (*state_styles_)[index] : ElementStateStyle{};
        if (property == "opacity") {
            style.opacity_ = Detail::ParseNumber(value);
            if (!style.opacity_) {
                return false;
            }
        } else if (property == "background" || property == "border-color") {
            const auto color = Detail::ParseColor(value);
            if (!color) {
                return false;
            }
            (property == "background" ? style.background_ : style.border_color_) = *color;
        } else {
            return {};
        }
        return SetStateStyle(static_cast<ElementState>(index), style);
    }
    return {};
}

}
