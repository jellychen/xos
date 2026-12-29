/**
 * @file element-state-transition.cc
 * @brief Retargets interaction paint transitions on the native frame clock.
 */

#include "element.h"

#include "../animation/state-transition.h"
#include "../../renderer/paint-border-style.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI {
namespace {

/**
 * @brief Default running time for the interaction spring preset.
 */
constexpr auto kInteractionDuration = std::chrono::milliseconds(240);

/**
 * @brief Read the transform at a normalized time, including any inherited motion.
 * @param transition Active state transition with a prepared transform.
 * @param time Normalized sample position.
 * @return Animated transform at that time.
 */
SkMatrix SampleTransform(const Detail::StateTransition& transition, double time) noexcept {
    const auto* velocity = transition.velocity_ ? &*transition.velocity_ : nullptr;
    double      weight   = 0;
    const auto  progress = transition.easing_.Evaluate(time, velocity ? &weight : nullptr);
    return transition.transform_->Sample(progress, velocity, weight);
}

/**
 * @brief Interpolate colors in premultiplied sRGB to avoid dark fades from transparency.
 * @param from Starting ARGB color.
 * @param to Ending ARGB color.
 * @param progress Normalized interpolation progress, between zero and one.
 * @return Straight-alpha color for Skia paint.
 */
SkColor MixColor(SkColor from, SkColor to, double progress) noexcept {
    const double fromAlpha = SkColorGetA(from);
    const double toAlpha   = SkColorGetA(to);
    const double alpha     = std::lerp(fromAlpha, toAlpha, progress);
    if (alpha < 0.5) {
        return SK_ColorTRANSPARENT;
    }
    const auto mix = [&](unsigned a, unsigned b) {
        return static_cast<unsigned>(
            std::lround(std::lerp(a * fromAlpha, b * toAlpha, progress) / alpha));
    };
    return SkColorSetARGB(
        static_cast<unsigned>(std::lround(alpha)),
        mix(SkColorGetR(from), SkColorGetR(to)),
        mix(SkColorGetG(from), SkColorGetG(to)),
        mix(SkColorGetB(from), SkColorGetB(to)));
}

/**
 * @brief Include a property in an interpolation only when both resolved values differ.
 * @tparam Value Solid color or opacity type.
 * @param from Previously visible value.
 * @param to Resolved value of the new state.
 * @return Starting sample or an absent field for an immediate change.
 */
template <typename Value>
std::optional<Value> InterpolationStart(
    std::optional<Value> from,
    std::optional<Value> to) noexcept {
    return from && to && from != to ? from : std::nullopt;
}

}

/**
 * @brief Configure the standard interaction spring used by the XML shorthand.
 * @return True after storing the preset.
 */
bool Element::SetDesktopTransition() {
    if (!SetStateTransition(std::chrono::milliseconds(180), Easing::EaseOut())) {
        return false;
    }
    state_transition_->desktop_timing_ = true;
    return true;
}

/**
 * @brief Enable the default 240 ms interaction spring for this element's state styles.
 * @return True after storing the preset.
 */
bool Element::SetStateTransition() {
    return SetStateTransition(kInteractionDuration, Easing::InteractiveSpring());
}

/**
 * @brief Configure animation timing, settling any outstanding transition.
 * @param duration Running time, or zero to clear the configuration.
 * @param easing Timing curve used when state changes.
 * @return True for a valid duration.
 */
bool Element::SetStateTransition(std::chrono::milliseconds duration, Easing easing) {
    if (duration < std::chrono::milliseconds::zero() || duration > std::chrono::hours(24)) {
        return false;
    }
    const bool running  = GetStateTransitionSample() != nullptr;
    const auto previous = GetTransform();
    if (duration == std::chrono::milliseconds::zero()) {
        StopStateTransition();
        state_transition_.reset();
    } else {
        if (!state_transition_) {
            state_transition_ = std::make_unique<Detail::StateTransition>();
        }
        StopStateTransition();
        state_transition_->desktop_timing_ = false;
        state_transition_->duration_       = duration;
        state_transition_->easing_         = easing;
    }
    if (running) {
        InvalidateStateStyle(previous);
    }
    return true;
}

/**
 * @brief Borrow only the paint sample of an active state transition.
 * @return Current animated fields, or null when resolved style values should be used directly.
 */
const ElementStateStyle* Element::GetStateTransitionSample() const noexcept {
    return state_transition_ && state_transition_->running_ ? &state_transition_->current_
                                                            : nullptr;
}

/**
 * @brief Read the state weight.
 * @param state State to apply.
 * @return The current state weight.
 */
float Element::GetStateWeight(ElementState state) const noexcept {
    if (state < ElementState::NORMAL || state > ElementState::ERROR_STATE) {
        return 0;
    }
    if (GetStateTransitionSample()) {
        return state_transition_->weights_[static_cast<std::size_t>(state)];
    }
    return GetStates().Has(state) ? 1.f : 0.f;
}

/**
 * @brief Sample the active fill transition for the current frame.
 * @param state State to apply.
 * @return The matching value, or no value if unavailable.
 */
std::optional<SkColor> Element::ResolveTransitionFill(ElementStates state) const noexcept {
    if (const auto fill = GetStateValue(&ElementStateStyle::background_, state)) {
        return fill;
    }
    return GetBaseTransitionFill();
}

/**
 * @brief Begin or reverse an interaction transition from the last displayed values.
 * @param previous Interaction state before changing input eligibility, focus or hover.
 */
void Element::UpdateStateTransition(ElementStates previous) noexcept {
    const auto target = GetStates();

    /*
     * Custom button artwork interpolates weights even without a style table.
     */
    if ((!state_styles_ && !TracksPress()) || previous == target) {
        return;
    }
    const auto previousMatrix = GetVisualTransform(previous);
    auto*      transition     = state_transition_.get();
    if (!transition || !CanStartAnimation() || bounds_.isEmpty() || !HasDisplayClock() ||
        GetWindowAppearance().reduced_motion_) {
        StopStateTransition();
        InvalidateStateStyle(previousMatrix);
        return;
    }

    /*
     * Resolve ordinary borders too, so a single hover/focus override has two endpoints.
     */
    const auto baseBorder = Element::GetPaintBorder().color_;
    const auto endpoints  = [&](ElementStates state) {
        return ElementStateStyle{
             .background_ = ResolveTransitionFill(state),
             .border_color_ =
                GetStateValue(&ElementStateStyle::border_color_, state).value_or(baseBorder),
             .opacity_ = GetStateValue(&ElementStateStyle::opacity_, state).value_or(opacity_),
             .transform_ =
                GetStateValue(&ElementStateStyle::transform_, state).value_or(GetBaseTransform())};
    };
    auto current       = endpoints(previous);
    auto to            = endpoints(target);
    current.transform_ = previousMatrix;
    if (const auto* sample = GetStateTransitionSample()) {
        if (sample->background_) {
            current.background_ = sample->background_;
        }
        if (sample->border_color_) {
            current.border_color_ = sample->border_color_;
        }
        if (sample->opacity_) {
            current.opacity_ = sample->opacity_;
        }
    }
    ElementStateStyle from{
        .background_   = InterpolationStart(current.background_, to.background_),
        .border_color_ = InterpolationStart(current.border_color_, to.border_color_),
        .opacity_      = InterpolationStart(current.opacity_, to.opacity_),
        .transform_    = InterpolationStart(current.transform_, to.transform_)};
    std::optional<Detail::AffineInterpolation>           transform;
    std::optional<Detail::AffineInterpolation::Velocity> velocity;
    if (transition->running_ && transition->transform_ && transition->easing_.IsSpring() &&
        (transition->sample_time_ > 0 || transition->velocity_)) {
        /*
         * Measure the derivative around the displayed sample, independently of display cadence.
         */
        constexpr double kStep  = 0.0001;
        const auto       before = std::max(transition->sample_time_ - kStep, 0.0);
        const auto       after  = std::min(transition->sample_time_ + kStep, 1.0);
        transform.emplace(*current.transform_, *to.transform_);
        auto incoming = transform->MeasureVelocity(
            SampleTransform(*transition, before),
            SampleTransform(*transition, after),
            after - before);
        if (std::ranges::any_of(incoming, [](double value) { return value != 0; })) {
            velocity.emplace(incoming);
            from.transform_ = current.transform_;
        } else {
            transform.reset();
        }
    }
    if (from.transform_ && !transform) {
        transform.emplace(*from.transform_, *to.transform_);
    }

    /*
     * Do not run a frame clock for semantic flags with no painted change.
     */
    const bool artwork =
        TracksPress() &&
        (transition->running_ ||
         previous.Has(ElementState::PRESSED) != target.Has(ElementState::PRESSED) ||
         previous.Has(ElementState::HOVER) != target.Has(ElementState::HOVER) ||
         previous.Has(ElementState::FOCUS) != target.Has(ElementState::FOCUS) ||
         previous.Has(ElementState::CHECKED) != target.Has(ElementState::CHECKED));
    if (from.background_ || from.border_color_ || from.opacity_ || from.transform_ || artwork) {
        if (!transition->running_) {
            for (std::size_t i = 0; i < transition->weights_.size(); ++i) {
                transition->weights_[i] = previous.Has(static_cast<ElementState>(i)) ? 1.f : 0.f;
            }
        }
        transition->start_weights_   = transition->weights_;
        transition->target_          = target;
        transition->active_duration_ = transition->duration_;
        if (transition->desktop_timing_) {
            using namespace std::chrono_literals;
            transition->active_duration_ =
                target.Has(ElementState::CHECKED) != previous.Has(ElementState::CHECKED) ? 160ms
                : target.Has(ElementState::PRESSED)                                      ? 80ms
                : previous.Has(ElementState::PRESSED) ||
                        previous.Has(ElementState::FOCUS) != target.Has(ElementState::FOCUS)
                    ? 180ms
                : target.Has(ElementState::HOVER) ? 150ms
                                                  : 200ms;
        }
        transition->from_        = from;
        transition->to_          = to;
        transition->current_     = from;
        transition->start_       = Window::Clock::now();
        transition->transform_   = transform;
        transition->velocity_    = velocity;
        transition->sample_time_ = 0;
        if (!transition->running_) {
            transition->running_ = true;
            ChangeFrameSources(1, true);
        }
    } else {
        StopStateTransition();
    }
    InvalidateStateStyle(previousMatrix);
}

/**
 * @brief Release the frame source registered by the current state transition.
 */
void Element::StopStateTransition() noexcept {
    if (state_transition_ && state_transition_->running_) {
        state_transition_->running_ = false;
        ChangeFrameSources(1, false);
    }
}

/**
 * @brief Sample all changed properties once, sharing the same eased progress.
 * @param timestamp Current monotonic frame time.
 * @param paced True when the window can continue requesting native frames.
 * @return True while the transition still requires native frames.
 */
bool Element::AdvanceStateTransition(Window::Clock::time_point timestamp, bool paced) noexcept {
    if (!GetStateTransitionSample()) {
        return false;
    }
    auto&      transition = *state_transition_;
    const auto previous   = transition.transform_ ? GetTransform() : SkMatrix::I();
    const auto elapsed    = timestamp - transition.start_;
    if (!paced || elapsed >= transition.active_duration_ || GetWindowAppearance().reduced_motion_) {
        StopStateTransition();
    } else {
        transition.sample_time_ = std::max(
            0.0,
            std::chrono::duration<double>(elapsed) /
                std::chrono::duration<double>(transition.active_duration_));
        const auto* velocity = transition.velocity_ ? &*transition.velocity_ : nullptr;
        double      weight   = 0;
        const auto  eased =
            transition.easing_.Evaluate(transition.sample_time_, velocity ? &weight : nullptr);
        const auto amount = std::clamp(eased, 0.0, 1.0);
        for (std::size_t i = 0; i < transition.weights_.size(); ++i) {
            const float end = transition.target_.Has(static_cast<ElementState>(i)) ? 1.f : 0.f;
            transition.weights_[i] =
                std::lerp(transition.start_weights_[i], end, static_cast<float>(amount));
        }
        const auto& from    = transition.from_;
        const auto& to      = transition.to_;
        auto&       current = transition.current_;
        if (from.background_) {
            current.background_ = MixColor(*from.background_, *to.background_, amount);
        }
        if (from.border_color_) {
            current.border_color_ = MixColor(*from.border_color_, *to.border_color_, amount);
        }
        if (from.opacity_) {
            current.opacity_ = static_cast<float>(std::lerp(*from.opacity_, *to.opacity_, amount));
        }
        if (transition.transform_) {
            current.transform_ = transition.transform_->Sample(eased, velocity, weight);
        }
    }
    if (transition.from_.background_ || transition.from_.border_color_ || TracksPress()) {
        InvalidatePaint(SkRect::MakeWH(bounds_.width(), bounds_.height()));
    }
    if (transition.from_.opacity_) {
        InvalidateCompositeOpacity();
    }
    if (transition.transform_) {
        InvalidateTransformChange(previous);
    }
    return transition.running_;
}

}
