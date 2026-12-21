/**
 * @file element-state-transition.cc
 * @brief Retargets interaction paint transitions on the native frame clock.
 */

#include "element.h"

#include "view/animation/state-transition.h"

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
        state_transition_->duration_ = duration;
        state_transition_->easing_   = easing;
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
 * @brief Begin or reverse an interaction transition from the last displayed values.
 * @param previous Interaction state before changing input eligibility, focus or hover.
 */
void Element::UpdateStateTransition(ElementState previous) noexcept {
    const auto target = GetState();
    if (!state_styles_ || previous == target) {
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

    const auto endpoints = [&](ElementState state) {
        return ElementStateStyle{
            .background_   = GetStateValue(&ElementStateStyle::background_, state),
            .border_color_ = GetStateValue(&ElementStateStyle::border_color_, state),
            .opacity_      = GetStateValue(&ElementStateStyle::opacity_, state).value_or(opacity_),
            .transform_ =
                GetStateValue(&ElementStateStyle::transform_, state).value_or(GetBaseTransform())};
    };
    auto current = endpoints(previous);
    auto to      = endpoints(target);
    if (current.background_.has_value() != to.background_.has_value()) {
        const auto base = GetBaseTransitionFill();
        (current.background_ ? to.background_ : current.background_) = base;
    }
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
        // Measure the derivative around the displayed sample, independently of display cadence.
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
    if (from.background_ || from.border_color_ || from.opacity_ || from.transform_) {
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
    if (!paced || elapsed >= transition.duration_) {
        StopStateTransition();
    } else {
        transition.sample_time_ = std::max(
            0.0,
            std::chrono::duration<double>(elapsed) /
                std::chrono::duration<double>(transition.duration_));
        const auto* velocity = transition.velocity_ ? &*transition.velocity_ : nullptr;
        double      weight   = 0;
        const auto  eased =
            transition.easing_.Evaluate(transition.sample_time_, velocity ? &weight : nullptr);
        const auto  amount  = std::clamp(eased, 0.0, 1.0);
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
    if (transition.from_.background_ || transition.from_.border_color_) {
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
