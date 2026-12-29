/**
 * @file animation-handle.h
 * @brief Provides a non-owning playback handle for component animations.
 */

#ifndef NXR_UI_VIEW_ANIMATION_HANDLE_H
#define NXR_UI_VIEW_ANIMATION_HANDLE_H

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

namespace XOS::UI {

class Element;
class Timeline;

/**
 * @brief RUNNING includes the initial delay. Completion and cancellation are terminal.
 */
enum class AnimationState : std::uint8_t {
    /**
     * @brief Running animation state for the animation handle.
     */
    RUNNING,

    /**
     * @brief Preserve the current position while playback is suspended.
     */
    PAUSED,

    /**
     * @brief Completed animation state for the animation handle.
     */
    COMPLETED,

    /**
     * @brief Cancelled animation state for the animation handle.
     */
    CANCELLED
};
using AnimationStateCallback = std::function<void(AnimationState)>;
struct AnimationOptions;
struct AnimationValues;

/**
 * @brief Controls a track without retaining the component that owns its clock.
 * @details Copying or destroying the handle does not change playback. Use it on the UI thread.
 */
class AnimationHandle final {
public:

    /**
     * @brief Construct an empty handle with no animation attached.
     */
    AnimationHandle() noexcept = default;

    /**
     * @brief Check whether this handle still refers to a scheduled track.
     * @return True for an active, delayed or paused animation.
     */
    [[nodiscard]] explicit operator bool() const noexcept;

    /**
     * @brief Query the live play state without sampling the animation.
     * @return True for a prepared or paused track. Empty and retired handles return false.
     */
    [[nodiscard]] bool IsPaused() const noexcept;

    /**
     * @brief Suspend playback at its current value.
     * @return True when the track changed to paused.
     */
    bool Pause() const noexcept;

    /**
     * @brief Begin or resume playback after a pause.
     * @return True when a paused track became eligible to play.
     */
    bool Play() const noexcept;

    /**
     * @brief Continue playback from the paused position.
     * @return True if the operation succeeds.
     */
    bool Resume() const noexcept {
        return Play();
    }

    /**
     * @brief Pause and return to the start without delivering completion.
     * @return True if the operation succeeds.
     */
    bool Reset() const {
        return (IsPaused() || Pause()) && Seek(std::chrono::milliseconds{0});
    }

    /**
     * @brief Preview a position immediately while preserving the playback state.
     * @param position Time from the first traversal's origin, excluding its outer delay.
     *                 For a timeline this is the same coordinate used by Timeline::Add.
     * @return True when sampled. Negative positions clamp to zero and finite tracks clamp
     *         at their end. Returns false for a retired track or an unrepresentable offset.
     * @details Seeking does not deliver completion. A running track continues on the frame clock.
     */
    bool Seek(std::chrono::milliseconds position) const;

    /**
     * @brief Read the full finite playback length after the initial delay.
     * @return Duration including all repeats, or no value for an indefinite or retired track.
     */
    [[nodiscard]] std::optional<std::chrono::milliseconds> GetDuration() const noexcept;

    /**
     * @brief Preview a fraction of a finite animation or timeline while retaining its play state.
     * @param fraction Fraction of total playback time, clamped to the range zero to one.
     * @return True when sampled. Nonfinite fractions and indefinite or retired tracks fail.
     * @details A seek to one displays the final pose without invoking completion.
     */
    bool SeekProgress(double fraction) const;

    /**
     * @brief Restore the starting pose and start playback again with its original delay.
     * @return True when a live track was restarted, including a staged or paused track.
     */
    bool Restart() const;

    /**
     * @brief End playback, apply the terminal values, and run completion.
     * @return True when the live track was completed.
     */
    bool Complete() const;

    /**
     * @brief Drop the track and leave the current values in place.
     * @return True when a track was removed.
     */
    bool Cancel() const noexcept;

    /**
     * @brief Stop immediately at the current pose, without invoking completion.
     * @return True if the operation succeeds.
     */
    bool Stop() const noexcept {
        return Cancel();
    }

    /**
     * @brief Replace the state observer and immediately report the current state. Pass {} to
     * unsubscribe.
     * @param observer Listener for subsequent state changes.
     * @return True if the event was handled.
     */
    bool OnState(AnimationStateCallback observer) const;

private:

    friend class Element;
    friend class AnimationBuilder;
    friend class Timeline;
    /**
     * @brief Allow the animation factory to connect the track to its target and handle.
     * @param target Element that owns the active track.
     * @param values Property endpoints for this animation.
     * @param options Timing, easing and repetition settings.
     * @param complete Optional callback invoked on successful completion.
     * @return Handle for observing or controlling the track.
     */
    friend AnimationHandle Animate(
        Element&                      target,
        const AnimationValues&        values,
        const AnimationOptions&       options,
        std::function<void(Element&)> complete);

    /**
     * @brief Create a handle for an ID on the given element's registry.
     * @param target Weak reference to the element driving the animation.
     * @param id Track identity returned by the registry.
     */
    AnimationHandle(std::weak_ptr<Element> target, std::uint64_t id) noexcept;

    /**
     * @brief Owner of the native playback track, retained weakly.
     */
    std::weak_ptr<Element> target_;

    /**
     * @brief Track identity on the owner, with zero representing an empty handle.
     */
    std::uint64_t id_ = 0;
};

}

#endif
