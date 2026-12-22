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

/** A weak target and a small, reusable list of endpoints. Construction never starts playback. */
class AnimationBuilder final {
public:
    /** Translation in logical points, relative to the laid-out position. */
    AnimationBuilder& X(float x) noexcept { x_ = x; return *this; }
    AnimationBuilder& Y(float y) noexcept { y_ = y; return *this; }
    AnimationBuilder& Move(float x, float y) noexcept { return X(x).Y(y); }
    AnimationBuilder& Scale(float factor) noexcept { scale_ = factor; return *this; }
    /** Target angle in degrees. Explicit full rotations are preserved. */
    AnimationBuilder& Rotate(float degrees) noexcept { rotation_ = degrees; return *this; }
    AnimationBuilder& Opacity(float alpha) noexcept { opacity_ = alpha; return *this; }
    AnimationBuilder& Width(float width) noexcept { width_ = width; return *this; }
    AnimationBuilder& Height(float height) noexcept { height_ = height; return *this; }
    AnimationBuilder& Size(float width, float height) noexcept { return Width(width).Height(height); }

    AnimationBuilder& Duration(std::chrono::milliseconds time) noexcept {
        options_.duration_ = time;
        return *this;
    }
    AnimationBuilder& Duration(int ms) noexcept { return Duration(std::chrono::milliseconds{ms}); }
    AnimationBuilder& Delay(std::chrono::milliseconds time) noexcept {
        options_.delay_ = time;
        return *this;
    }
    AnimationBuilder& Delay(int ms) noexcept { return Delay(std::chrono::milliseconds{ms}); }
    AnimationBuilder& Ease(Easing easing) noexcept { options_.easing_ = easing; return *this; }
    AnimationBuilder& Ease(std::string_view name) noexcept;
    AnimationBuilder& Spring() noexcept { return Ease(Easing::InteractiveSpring()); }
    /** Total traversals, zero for indefinite playback. */
    AnimationBuilder& Loop(int count = 0) noexcept {
        if (count < 0) valid_ = false;
        else options_.iterations_ = static_cast<std::uint32_t>(count);
        return *this;
    }
    AnimationBuilder& Alternate(bool value = true) noexcept { options_.alternate_ = value; return *this; }
    AnimationBuilder& Reverse(bool value = true) noexcept { options_.reversed_ = value; return *this; }
    AnimationBuilder& Paused(bool value = true) noexcept { options_.autoplay_ = !value; return *this; }

    /** Sample eased progress after applying properties. The owner is invalidated automatically. */
    AnimationBuilder& OnUpdate(std::function<void(double)> callback);
    AnimationBuilder& OnUpdate(std::function<void(Element&, double)> callback) {
        update_ = std::move(callback);
        return *this;
    }
    /** Interpolate a scalar on this same track. Replaces any previous update callback. */
    AnimationBuilder& Value(double from, double to, std::function<void(double)> callback);

    /** Observe running, pause, resume and termination, including automatic cancellation. */
    AnimationBuilder& OnState(AnimationStateCallback callback) {
        state_ = std::move(callback);
        return *this;
    }
    AnimationBuilder& OnComplete(std::function<void()> callback) {
        complete_ = std::move(callback);
        return *this;
    }

    /** Resolve omitted properties from the current pose at play time. Invalid requests do nothing. */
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

    AnimationHandle Play(int ms) { return Duration(ms).Play(); }
    AnimationHandle Play(std::chrono::milliseconds time) { return Duration(time).Play(); }

private:
    friend class Element;
    explicit AnimationBuilder(std::weak_ptr<Element> target) noexcept : target_(std::move(target)) {}
    bool Parse(std::string_view declaration) noexcept;

    std::weak_ptr<Element> target_;
    AnimationOptions options_;
    std::optional<float> x_, y_, rotation_, scale_, opacity_, width_, height_;
    std::function<void(Element&, double)> update_;
    AnimationStateCallback state_;
    std::function<void()> complete_;
    bool valid_ = true;
};

}

#endif
