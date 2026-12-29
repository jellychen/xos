/**
 * @file element-state.cc
 * @brief Applies shared interaction state and its paint overrides.
 */

#include "element.h"

#include "element-host.h"
#include "../attr/attributes.h"
#include "../attr/transform-attributes.h"

#include <cmath>

namespace XOS::UI {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kEase[]              = "ease";
constexpr char kLinear[]            = "linear";
constexpr char kEaseIn[]            = "ease-in";
constexpr char kEaseOut[]           = "ease-out";
constexpr char kEaseInOut[]         = "ease-in-out";
constexpr char kSpringText[]        = "spring";
constexpr char kCubicBezierPrefix[] = "cubic-bezier(";
constexpr char kSpringPrefix[]      = "spring(";
constexpr char kMs[]                = "ms";
constexpr char kNone[]              = "none";
constexpr char kNormal[]            = "normal";
constexpr char kHover[]             = "hover";
constexpr char kFocus[]             = "focus";
constexpr char kDisabled[]          = "disabled";

/**
 * @brief Declarative property names.
 */
constexpr char kTransitionAttribute[]  = "transition";
constexpr char kOpacityAttribute[]     = "opacity";
constexpr char kTransformAttribute[]   = "transform";
constexpr char kBackgroundAttribute[]  = "background";
constexpr char kBorderColorAttribute[] = "border-color";

/**
 * @brief Spacing permitted between declarative transition tokens.
 */
constexpr std::string_view kTransitionWhitespace = " \t\r\n\f";

/**
 * @brief Trim a timing token without allocating storage.
 * @param value Original token.
 * @return Borrowed text with leading and trailing spacing removed.
 */
std::string_view TrimTiming(std::string_view value) noexcept {
    const auto first = value.find_first_not_of(kTransitionWhitespace);
    return first == std::string_view::npos
               ? std::string_view{}
               : value.substr(first, value.find_last_not_of(kTransitionWhitespace) - first + 1);
}

/**
 * @brief Parse comma-separated easing parameters without allocating storage.
 * @tparam Count Number of required parameters.
 * @param value Expression after the function's opening parenthesis.
 * @return Parameters or an empty result for incomplete or invalid syntax.
 */
template <std::size_t Count>
std::optional<std::array<float, Count>> ParseCurveParameters(std::string_view value) noexcept {
    if (!value.ends_with(')')) {
        return {};
    }
    value.remove_suffix(1);
    std::array<float, Count> parameters;
    for (std::size_t index = 0; index < parameters.size(); ++index) {
        const auto comma = value.find(',');
        if ((comma == std::string_view::npos) != (index + 1 == parameters.size())) {
            return {};
        }
        const auto parameter = Detail::ParseNumber(TrimTiming(value.substr(0, comma)));
        if (!parameter) {
            return {};
        }
        parameters[index] = *parameter;
        if (comma != std::string_view::npos) {
            value.remove_prefix(comma + 1);
        }
    }
    return parameters;
}

/**
 * @brief Read a named easing, a spring response or four Bézier control coordinates.
 * @param value Trimmed XML easing expression, with an empty expression selecting ease.
 * @return Timing curve or no value when invalid.
 */
std::optional<Easing> ParseTransitionEasing(std::string_view value) noexcept {
    if (value.empty() || value == kEase) {
        return Easing::Ease();
    }
    if (value == kLinear) {
        return Easing{};
    }
    if (value == kEaseIn) {
        return Easing::EaseIn();
    }
    if (value == kEaseOut) {
        return Easing::EaseOut();
    }
    if (value == kEaseInOut) {
        return Easing::EaseInOut();
    }
    if (value == kSpringText) {
        return Easing::InteractiveSpring();
    }

    constexpr std::string_view kBezier = kCubicBezierPrefix;
    if (value.starts_with(kBezier)) {
        if (const auto points = ParseCurveParameters<4>(value.substr(kBezier.size()))) {
            const auto& [x1, y1, x2, y2] = *points;
            return Easing::CubicBezier(x1, y1, x2, y2);
        }
    }
    constexpr std::string_view kSpring = kSpringPrefix;
    if (value.starts_with(kSpring)) {
        if (const auto parameters = ParseCurveParameters<2>(value.substr(kSpring.size()))) {
            const auto& [dampingRatio, naturalCycles] = *parameters;
            return Easing::Spring(dampingRatio, naturalCycles);
        }
    }
    return {};
}

/**
 * @brief Convert explicit milliseconds or seconds to a bounded animation duration.
 * @param value Timing token including an ms or s suffix.
 * @return Duration rounded to whole milliseconds, or no value when invalid.
 */
std::optional<std::chrono::milliseconds> ParseTransitionDuration(std::string_view value) noexcept {
    const bool milliseconds = value.ends_with(kMs);
    if (!value.ends_with('s')) {
        return {};
    }
    const auto count = Detail::ParseNumber(value.substr(0, value.size() - (milliseconds ? 2 : 1)));
    if (!count || *count < 0) {
        return {};
    }
    const auto duration = std::round(static_cast<double>(*count) * (milliseconds ? 1 : 1000));
    if (duration > std::chrono::milliseconds(std::chrono::hours(24)).count()) {
        return {};
    }
    return std::chrono::milliseconds(static_cast<std::chrono::milliseconds::rep>(duration));
}

}

/**
 * @brief Change local input eligibility and retire input to newly disabled descendants.
 * @param enabled True to allow interaction in an enabled ancestor branch.
 */
void Element::SetEnabled(bool enabled) {
    if (enabled_ != enabled) {
        enabled_ = enabled;
        RefreshEnabled(!parent_ || parent_->IsEnabled());
        InvalidateAccessibilityTree();
        InvalidateAppearance();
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
    if (!effective_enabled_) {
        return false;
    }
    if (frame_action_) {
        const auto* root = this;
        while (root->parent_) {
            root = root->parent_;
        }
        if (root->host_) {
            return root->host_->window_->AllowsFrameAction(*frame_action_);
        }
    }
    return true;
}

/**
 * @brief Refresh inherited state where a branch actually changes.
 * @param parentEnabled Effective state of the attached parent, or true for a root.
 */
void Element::RefreshEnabled(bool parentEnabled) noexcept {
    const bool enabled = enabled_ && parentEnabled;
    if (effective_enabled_ != enabled) {
        const auto previous = GetStates();
        effective_enabled_  = enabled;
        ++paint_revision_;
        UpdateStateTransition(previous);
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
        InvalidateAppearance();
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
 * @return Disabled takes priority. A configured press temporarily overrides focus.
 */
ElementState Element::GetState() const noexcept {
    if (!IsEnabled()) {
        return ElementState::DISABLED;
    }
    if (state_preview_) {
        return *state_preview_;
    }
    if (pointer_pressed_ && TracksPress()) {
        return ElementState::PRESSED;
    }
    if (interaction_focused_) {
        return ElementState::FOCUS;
    }
    return hovered_ ? ElementState::HOVER : ElementState::NORMAL;
}

/**
 * @brief Read the active interaction and semantic flags.
 * @return The current states.
 */
ElementStates Element::GetStates() const noexcept {
    auto states = visual_states_;
    if (!IsEnabled()) {
        states.Set(ElementState::DISABLED, true);
    } else if (state_preview_) {
        states.Set(*state_preview_, true);
    } else {
        states.Set(ElementState::HOVER, hovered_);
        states.Set(ElementState::FOCUS, interaction_focused_);
        states.Set(ElementState::PRESSED, pointer_pressed_ && TracksPress());
        states.Set(
            ElementState::NORMAL,
            !hovered_ && !interaction_focused_ && !(pointer_pressed_ && TracksPress()));
    }
    return states;
}

/**
 * @brief Update the visual state.
 * @param state State to apply.
 * @param enabled Visual state to apply.
 * @return True if the change to visual state was accepted.
 */
bool Element::SetVisualState(ElementState state, bool enabled) noexcept {
    if (state < ElementState::SELECTED || state > ElementState::ERROR_STATE) {
        return false;
    }
    if (visual_states_.Has(state) == enabled) {
        return true;
    }
    const auto previous = GetStates();
    visual_states_.Set(state, enabled);
    if (state_styles_) {
        UpdateStateTransition(previous);
    } else {
        InvalidateAppearance();
    }
    return true;
}

/**
 * @brief Preview a style without dispatching input, moving focus or changing selection.
 * @param state State to apply.
 */
void Element::SetStatePreview(std::optional<ElementState> state) noexcept {
    if (state == state_preview_ ||
        (state && (*state < ElementState::NORMAL || *state > ElementState::PRESSED))) {
        return;
    }
    const auto previous = GetStates();
    state_preview_      = state;
    if (state_styles_) {
        UpdateStateTransition(previous);
    } else if (previous != GetStates()) {
        InvalidateAppearance();
    }
}

/**
 * @brief Update pressed feedback for the active pointer gesture.
 * @param pressed Pressed for pointer pressed.
 */
void Element::SetPointerPressed(bool pressed) noexcept {
    if (pointer_pressed_ == pressed) {
        return;
    }
    const auto previous = GetStates();
    pointer_pressed_    = pressed;
    if (TracksPress()) {
        UpdateStateTransition(previous);
    }
}

/**
 * @brief Retarget the interaction style when pointer hover changes.
 * @param hovered Whether the pointer is over this element or one of its descendants.
 */
void Element::SetHovered(bool hovered) noexcept {
    if (hovered_ != hovered) {
        const auto previous = GetStates();
        hovered_            = hovered;
        UpdateStateTransition(previous);
        if (hovered) {
            OnPointerEnter();
        } else {
            OnPointerLeave();
        }
    }
}

/**
 * @brief Record whether the last focus change came from pointer input.
 * @param pointer Whether focus was requested by a pointer.
 */
void Element::SetPointerFocus(bool pointer) noexcept {
    if (pointer_focus_ == pointer) {
        return;
    }
    pointer_focus_ = pointer;
    if (interaction_focused_) {
        InvalidateAppearance();
    }
}

/**
 * @brief Retarget the interaction style before dispatching focus or blur.
 * @param focused Whether the element owns the logical focus.
 */
void Element::SetInteractionFocused(bool focused) noexcept {
    if (interaction_focused_ != focused) {
        const auto previous  = GetStates();
        interaction_focused_ = focused;

        /*
         * Keep the previous input source while the focus artwork fades out.
         * SetFocus supplies a fresh source before each new focus session.
         */
        UpdateStateTransition(previous);
    }
}

/**
 * @brief Read the current fill override.
 * @return State fill, normal fill override, or no override.
 */
std::optional<SkColor> Element::GetStateBackground() const noexcept {
    return GetPaintStateColor(&ElementStateStyle::background_);
}

/**
 * @brief Prevent a retained logical focus from displaying the active window's colors.
 * @param field The background or border style member.
 * @return Resolved paint color, or empty when the normal drawing supplies it.
 */
std::optional<SkColor> Element::GetPaintStateColor(
    std::optional<SkColor> ElementStateStyle::* field) const noexcept {
    if (!state_styles_) {
        return {};
    }
    auto state = GetStates();

    /*
     * An inactive window only suppresses actual focus colors. Bypassing the
     * transition sample for unrelated properties makes a press flash instantly.
     */
    if (state.Has(ElementState::FOCUS) && !HasActiveWindow() &&
        (*state_styles_)[static_cast<std::size_t>(ElementState::FOCUS)].*field) {
        state.Set(ElementState::FOCUS, false);
        return GetStateValue(field, state);
    }
    if (const auto* sample = GetStateTransitionSample(); sample && sample->*field) {
        return sample->*field;
    }
    return GetStateValue(field, state);
}

/**
 * @brief Read the local opacity applied while compositing this element's subtree.
 * @return Fraction from zero to one, independent of parent opacity.
 */
float Element::GetOpacity() const noexcept {
    return GetPaintStateValue(&ElementStateStyle::opacity_).value_or(opacity_);
}

/**
 * @brief Resolve inherited opacity for a layer composited outside the Skia scene.
 * @return Product of this view's opacity and its live ancestors' opacities.
 */
float Element::GetEffectiveOpacity() const noexcept {
    float opacity = GetOpacity();
    for (const auto* ancestor = parent_; ancestor && opacity > 0; ancestor = ancestor->parent_) {
        opacity *= ancestor->GetOpacity();
    }
    return opacity;
}

/**
 * @brief Install a validated paint override for one state.
 * @param state Interaction state.
 * @param style Paint overrides to copy.
 * @return True when both the state and opacity are valid.
 */
bool Element::SetStateStyle(ElementState state, const ElementStateStyle& style) {
    const auto index = static_cast<std::size_t>(state);
    if (index > static_cast<std::size_t>(ElementState::ERROR_STATE) ||
        (style.opacity_ && !(*style.opacity_ >= 0 && *style.opacity_ <= 1)) ||
        (style.transform_ &&
         (!style.transform_->isFinite() || style.transform_->hasPerspective()))) {
        return false;
    }
    const auto previous = GetTransform();
    if (!state_styles_) {
        state_styles_ = std::make_unique<StateStyles>();
    }
    StopStateTransition();
    state_styles_->Set(index, style);
    if (state == ElementState::PRESSED) {
        has_pressed_style_ =
            style.opacity_ || style.background_ || style.border_color_ || style.transform_;
    }
    InvalidateStateStyle(previous);
    return true;
}

/**
 * @brief Repaint state-specific drawing and retire prior transformed coverage if needed.
 * @param previous Visual matrix before the state changed.
 */
void Element::InvalidateStateStyle(const SkMatrix& previous) noexcept {
    InvalidateTransformChange(previous);
    InvalidateAppearance();
}

/**
 * @brief Parse transition timing or a state-specific appearance override.
 * @param name Complete XML attribute name.
 * @param value Declarative paint value.
 * @return Application result, or no value when the attribute belongs to another property.
 */
std::optional<bool> Element::SetStateAttribute(std::string_view name, std::string_view value) {
    if (name == kTransitionAttribute) {
        value = TrimTiming(value);
        if (value == kNone) {
            return SetStateTransition({});
        }
        if (value == "desktop") {
            return SetDesktopTransition();
        }
        if (value == kSpringText) {
            return SetStateTransition();
        }
        const auto separator = value.find_first_of(kTransitionWhitespace);
        const auto duration  = ParseTransitionDuration(value.substr(0, separator));
        const auto easing    = ParseTransitionEasing(
            separator == std::string_view::npos ? std::string_view{}
                                                : TrimTiming(value.substr(separator)));
        return duration && easing && SetStateTransition(*duration, *easing);
    }
    if (name.starts_with("state-")) {
        constexpr std::pair<std::string_view, ElementState> flags[]{
            {"state-selected",    ElementState::SELECTED},
            { "state-checked",     ElementState::CHECKED},
            {"state-readonly",   ElementState::READ_ONLY},
            { "state-loading",     ElementState::LOADING},
            {   "state-error", ElementState::ERROR_STATE}
        };
        for (const auto& [key, state] : flags) {
            if (key == name) {
                const auto enabled = Detail::ParseBoolean(value);
                return enabled && SetVisualState(state, *enabled);
            }
        }
    }
    const auto dash = name.find('-');
    if (dash == std::string_view::npos) {
        return {};
    }
    constexpr std::array<std::string_view, 10> names{
        kNormal,
        kHover,
        kFocus,
        kDisabled,
        "pressed",
        "selected",
        "checked",
        "readonly",
        "loading",
        "error"};
    for (std::size_t index = 0; index < names.size(); ++index) {
        if (name.substr(0, dash) != names[index]) {
            continue;
        }
        const auto property = name.substr(dash + 1);
        auto       style    = state_styles_ ? (*state_styles_)[index] : ElementStateStyle{};
        if (property == kOpacityAttribute) {
            style.opacity_ = Detail::ParseNumber(value);
            if (!style.opacity_) {
                return false;
            }
        } else if (property == kTransformAttribute) {
            style.transform_ = Detail::ParseTransform(value);
            if (!style.transform_) {
                return false;
            }
        } else if (property == kBackgroundAttribute || property == kBorderColorAttribute) {
            const auto color = Detail::ParseColor(value);
            if (!color) {
                return false;
            }
            (property == kBackgroundAttribute ? style.background_ : style.border_color_) = *color;
        } else {
            return {};
        }
        return SetStateStyle(static_cast<ElementState>(index), style);
    }
    return {};
}

}
