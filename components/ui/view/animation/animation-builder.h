/**
 * @file animation-builder.h
 * @brief Builds a single, explicitly started group of component animations.
 */

#ifndef NXR_UI_VIEW_ANIMATION_ANIMATION_BUILDER_H
#define NXR_UI_VIEW_ANIMATION_ANIMATION_BUILDER_H

#include "animation-handle.h"
#include "animation-options.h"

#include <string_view>
#include <utility>

namespace XOS::UI {

/**
 * @brief A weak target and a small, reusable list of endpoints. Construction never starts playback.
 */
class AnimationBuilder final {
public:

    /**
     * @brief Translation in logical points, relative to the laid-out position.
     * @param x Horizontal coordinate.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& X(float x) noexcept {
        x_ = x;
        return *this;
    }

    /**
     * @brief Configure the vertical translation endpoint for this animation.
     * @param y Vertical coordinate.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Y(float y) noexcept {
        y_ = y;
        return *this;
    }

    /**
     * @brief Configure the translation endpoint for this animation.
     * @param x Horizontal coordinate.
     * @param y Vertical coordinate.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Move(float x, float y) noexcept {
        return X(x).Y(y);
    }

    /**
     * @brief Configure the uniform scale endpoint for this animation.
     * @param factor Factor.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Scale(float factor) noexcept {
        scale_ = factor;
        return *this;
    }

    /**
     * @brief Target angle in degrees. Explicit full rotations are preserved.
     * @param degrees Degrees.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Rotate(float degrees) noexcept {
        rotation_ = degrees;
        return *this;
    }

    /**
     * @brief Configure the layer opacity for this animation.
     * @param alpha Alpha.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Opacity(float alpha) noexcept {
        opacity_ = alpha;
        return *this;
    }

    /**
     * @brief Configure the layout width for this animation.
     * @param width Horizontal extent in the target coordinate space.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Width(float width) noexcept {
        width_ = width;
        return *this;
    }

    /**
     * @brief Configure the layout height for this animation.
     * @param height Vertical extent in the target coordinate space.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Height(float height) noexcept {
        height_ = height;
        return *this;
    }

    /**
     * @brief Configure the target dimensions for the animation.
     * @param width Horizontal extent in the target coordinate space.
     * @param height Vertical extent in the target coordinate space.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Size(float width, float height) noexcept {
        return Width(width).Height(height);
    }

    /**
     * @brief Configure the playback duration for this animation.
     * @param time Time at which to evaluate the current state.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Duration(std::chrono::milliseconds time) noexcept {
        options_.duration_ = time;
        return *this;
    }

    /**
     * @brief Configure the playback duration for this animation.
     * @param ms Duration in milliseconds.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Duration(int ms) noexcept {
        return Duration(std::chrono::milliseconds{ms});
    }

    /**
     * @brief Configure the start delay for this animation.
     * @param time Time at which to evaluate the current state.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Delay(std::chrono::milliseconds time) noexcept {
        options_.delay_ = time;
        return *this;
    }

    /**
     * @brief Configure the start delay for this animation.
     * @param ms Duration in milliseconds.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Delay(int ms) noexcept {
        return Delay(std::chrono::milliseconds{ms});
    }

    /**
     * @brief Configure the easing curve for this animation.
     * @param easing Easing.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Ease(Easing easing) noexcept {
        options_.easing_ = easing;
        return *this;
    }

    /**
     * @brief Configure the easing curve for this animation.
     * @param name Easing curve to apply.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Ease(std::string_view name) noexcept;

    /**
     * @brief Configure the spring response for this animation.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Spring() noexcept {
        return Ease(Easing::InteractiveSpring());
    }

    /**
     * @brief Total traversals, zero for indefinite playback.
     * @param count Number of entries in the range.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Loop(int count = 0) noexcept {
        if (count < 0) {
            valid_ = false;
        } else {
            options_.iterations_ = static_cast<std::uint32_t>(count);
        }
        return *this;
    }

    /**
     * @brief Configure the alternating playback mode for this animation.
     * @param value Alternating playback mode to apply.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Alternate(bool value = true) noexcept {
        options_.alternate_ = value;
        return *this;
    }

    /**
     * @brief Configure the playback direction for this animation.
     * @param value Playback direction to apply.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Reverse(bool value = true) noexcept {
        options_.reversed_ = value;
        return *this;
    }

    /**
     * @brief Configure the initial pause state for this animation.
     * @param value Initial pause state to apply.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Paused(bool value = true) noexcept {
        options_.autoplay_ = !value;
        return *this;
    }

    /**
     * @brief Sample eased progress after applying properties. The owner is invalidated
     * automatically.
     * @param callback Handler for subsequent notifications.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& OnUpdate(std::function<void(double)> callback);

    /**
     * @brief Sample eased progress after applying properties. The owner is invalidated
     * automatically.
     * @param callback Handler for subsequent notifications.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& OnUpdate(std::function<void(Element&, double)> callback) {
        update_ = std::move(callback);
        return *this;
    }

    /**
     * @brief Interpolate a scalar on this same track. Replaces any previous update callback.
     * @param from From.
     * @param to To.
     * @param callback Handler for subsequent notifications.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& Value(double from, double to, std::function<void(double)> callback);

    /**
     * @brief Observe running, pause, resume and termination, including automatic cancellation.
     * @param callback Handler for subsequent notifications.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& OnState(AnimationStateCallback callback) {
        state_ = std::move(callback);
        return *this;
    }

    /**
     * @brief Configure the completion handler for this animation.
     * @param callback Handler for subsequent notifications.
     * @return This animation builder for chained calls.
     */
    AnimationBuilder& OnComplete(std::function<void()> callback) {
        complete_ = std::move(callback);
        return *this;
    }

    /**
     * @brief Resolve omitted properties from the current pose at play time. Invalid requests do
     * nothing.
     * @return Handle for observing or controlling playback.
     */
    AnimationHandle Play() const;

    /**
     * @brief Apply a declaration to a copy of the configured animation and start playback.
     * @param declaration Properties and timing overrides in the native animation syntax.
     * @return An empty handle on invalid input. A failed parse leaves this builder intact.
     */
    [[nodiscard]] AnimationHandle Play(std::string_view declaration) const {
        /*
         * Retain fluent callbacks and defaults even when the declaration is rejected.
         */
        auto group = *this;
        return group.Parse(declaration) ? group.Play() : AnimationHandle{};
    }

    /**
     * @brief Start playback using the accumulated animation settings.
     * @param ms Duration in milliseconds.
     * @return Handle for observing or controlling playback.
     */
    AnimationHandle Play(int ms) {
        return Duration(ms).Play();
    }

    /**
     * @brief Start playback using the accumulated animation settings.
     * @param time Time at which to evaluate the current state.
     * @return Handle for observing or controlling playback.
     */
    AnimationHandle Play(std::chrono::milliseconds time) {
        return Duration(time).Play();
    }

private:

    friend class Element;

    /**
     * @brief Initialize the animation builder with the supplied target.
     * @param target Destination of the operation.
     */
    explicit AnimationBuilder(std::weak_ptr<Element> target) noexcept : target_(std::move(target)) {
    }

    /**
     * @brief Decode a declarative animation specification.
     * @param declaration Layout declaration to instantiate.
     * @return True if the operation succeeds.
     */
    bool Parse(std::string_view declaration) noexcept;

    /**
     * @brief Element whose presentation properties will be animated.
     */
    std::weak_ptr<Element> target_;

    /**
     * @brief Playback timing and interpolation settings.
     */
    AnimationOptions options_;

    /**
     * @brief Target horizontal translation in logical pixels.
     */
    std::optional<float> x_;

    /**
     * @brief Target vertical translation in logical pixels.
     */
    std::optional<float> y_;

    /**
     * @brief Target rotation of the element transform.
     */
    std::optional<float> rotation_;

    /**
     * @brief Target uniform scale relative to the original element.
     */
    std::optional<float> scale_;

    /**
     * @brief Target opacity between transparent zero and opaque one.
     */
    std::optional<float> opacity_;

    /**
     * @brief Target layout width in logical pixels.
     */
    std::optional<float> width_;

    /**
     * @brief Target layout height in logical pixels.
     */
    std::optional<float> height_;

    /**
     * @brief Per-frame callback receiving the interpolated state.
     */
    std::function<void(Element&, double)> update_;

    /**
     * @brief Playback state shared with the animation handle.
     */
    AnimationStateCallback state_;

    /**
     * @brief Completion handler retained until playback ends.
     */
    std::function<void()> complete_;

    /**
     * @brief Whether the accumulated settings can start a new track.
     */
    bool valid_ = true;
};

}

#endif
