/**
 * @file lottie.h
 * @brief Declares a display-paced Skottie animation view.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_LOTTIE_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_LOTTIE_H

#include "../../base/element.h"

class SkStream;

namespace skottie {
class Animation;
}

namespace XOS::UI {

/**
 * @brief Plays a Lottie animation with Skia Skottie.
 */
class LottieView final : public Element {
public:

    /**
     * @brief Construct an empty asset view.
     */
    LottieView();

    /**
     * @brief Release the owned Skia asset.
     */
    ~LottieView() override;

    /**
     * @brief Set src, json, autoplay, loop, speed or progress or an inherited Element attribute.
     * @param name Property name.
     * @param value Attribute value.
     * @return True if the attribute was applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Identify the native accessibility role exposed by this control.
     * @return Role reported to the native accessibility bridge.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override {
        return AccessibleImageRole();
    }

    /**
     * @brief Parse and install a Lottie animation.
     * @param json Complete Lottie JSON.
     * @return True when Skottie loaded the animation.
     */
    [[nodiscard]] bool SetAnimation(std::string_view json);

    /**
     * @brief Load an animation from a local JSON file.
     * @param path Local animation file.
     * @return True when Skottie loaded the file.
     */
    [[nodiscard]] bool LoadFile(std::string_view path);

    /**
     * @brief Start or resume playback on subsequent native display ticks.
     */
    void Play() noexcept;

    /**
     * @brief Pause playback at its current time.
     */
    void Pause() noexcept;

    /**
     * @brief Seek without changing playback state.
     * @param progress Finite fraction of total duration, clamped from zero to one.
     */
    void Seek(float progress) noexcept;

    /**
     * @brief Update repeat behavior.
     * @param loop True to continue from the beginning on completion.
     */
    void SetLoop(bool loop) noexcept;

    /**
     * @brief Install a callback for completion of a non-repeating animation.
     * @param callback Receiver or empty to clear.
     */
    void SetOnFinished(std::function<void()> callback);

private:

    /**
     * @brief Release pending animation state when the host stops advancing frames.
     */
    void OnAnimationsStopped() noexcept override {
        Pause();
    }

    /**
     * @brief Parse Skottie data and initialize the first frame.
     * @param stream Borrowed JSON source.
     * @param directory Optional directory for relative assets.
     * @return True on successful loading.
     */
    bool Load(SkStream& stream, std::string_view directory);

    /**
     * @brief Advance playback on the running UI clock.
     * @param timestamp Current monotonic frame time.
     * @return True while another native frame is required.
     */
    bool OnFrame(Window::Clock::time_point timestamp) override;

    /**
     * @brief Measure the current asset for Yoga.
     * @return Natural logical dimensions, or zero before loading.
     */
    [[nodiscard]] SkSize MeasureContent() const noexcept override;

    /**
     * @brief Draw the current content through Skia.
     * @param canvas Borrowed local canvas.
     * @param bounds Logical content area.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Owned Skottie scene and playback state.
     */
    sk_sp<skottie::Animation> animation_;

    /**
     * @brief Most recent animation tick, cleared after a seek or pause.
     */
    std::optional<Window::Clock::time_point> last_frame_;

    /**
     * @brief Completion callback retained during delivery.
     */
    std::shared_ptr<std::function<void()>> finished_;

    /**
     * @brief Current animation time in seconds.
     */
    double seconds_ = 0;

    /**
     * @brief Positive multiplier applied to elapsed playback time.
     */
    float speed_ = 1;

    /**
     * @brief True when the animation requests native display ticks.
     */
    bool playing_ = false;

    /**
     * @brief True when playback wraps after reaching the end.
     */
    bool loop_ = false;
};

}

#endif
