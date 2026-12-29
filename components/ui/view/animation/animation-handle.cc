/**
 * @file animation-handle.cc
 * @brief Routes animation controls to the live component registry.
 */

#include "animation-handle.h"

#include "../base/element.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {

/**
 * @brief Remember the registry and stable identity returned at scheduling time.
 * @param target Weak reference to the registry owner.
 * @param id Animation identity.
 */
AnimationHandle::AnimationHandle(std::weak_ptr<Element> target, std::uint64_t id) noexcept
    : target_(std::move(target)), id_(id) {
}

/**
 * @brief Resolve the handle without creating or reviving a canceled track.
 * @return True when the track can still be controlled.
 */
AnimationHandle::operator bool() const noexcept {
    const auto target = target_.lock();
    return target && target->HasAnimation(id_);
}

/**
 * @brief Read the current play state from the timing owner.
 * @return True when the live track is paused.
 */
bool AnimationHandle::IsPaused() const noexcept {
    const auto target = target_.lock();
    return target && target->IsAnimationPaused(id_);
}

/**
 * @brief Freeze the displayed value of a live track.
 * @return True when playback was suspended.
 */
bool AnimationHandle::Pause() const noexcept {
    const auto target = target_.lock();
    return target && target->PauseAnimation(id_);
}

/**
 * @brief Begin a staged track or resume it after pausing.
 * @return True when the track started advancing again.
 */
bool AnimationHandle::Play() const noexcept {
    const auto target = target_.lock();
    return target && target->ResumeAnimation(id_);
}

/**
 * @brief Sample a live animation without switching its running or paused state.
 * @param position Logical time in milliseconds.
 * @return True when the registry sampled the requested position.
 */
bool AnimationHandle::Seek(std::chrono::milliseconds position) const {
    const auto target = target_.lock();
    return target && target->SeekAnimation(id_, position);
}

/**
 * @brief Read the full duration of the finite animation registered with the owner.
 * @return Playback time excluding the delay, or no value when it is unavailable.
 */
std::optional<std::chrono::milliseconds> AnimationHandle::GetDuration() const noexcept {
    const auto target = target_.lock();
    return target ? target->GetAnimationDuration(id_) : std::nullopt;
}

/**
 * @brief Resolve a normalized playhead position and preview it on the current track.
 * @param fraction Fraction of finite playback time.
 * @return True when the requested position was applied.
 */
bool AnimationHandle::SeekProgress(double fraction) const {
    const auto target = target_.lock();
    if (!target || !std::isfinite(fraction)) {
        return false;
    }
    const auto duration = target->GetAnimationDuration(id_);
    return duration && target->SeekAnimation(id_, *duration * std::clamp(fraction, 0.0, 1.0));
}

/**
 * @brief Return a live animation to its initial pose and arm its frame source.
 * @return True when the registry restarted the live track.
 */
bool AnimationHandle::Restart() const {
    const auto target = target_.lock();
    return target && target->RestartAnimation(id_);
}

/**
 * @brief Apply the terminal values and dispatch the completion callback once.
 * @return True when the registry finished a live track.
 */
bool AnimationHandle::Complete() const {
    const auto target = target_.lock();
    return target && target->FinishAnimation(id_);
}

/**
 * @brief Set the observer and immediately report the current state of a live track.
 * @param observer Listener for subsequent state changes.
 * @return True if the event was handled.
 */
bool AnimationHandle::OnState(AnimationStateCallback observer) const {
    const auto target = target_.lock();
    return target && target->ObserveAnimation(id_, std::move(observer));
}

/**
 * @brief Release the track without applying its terminal values.
 * @return True when the animation handle can cel.
 */
bool AnimationHandle::Cancel() const noexcept {
    const auto target = target_.lock();
    return target && target->CancelAnimation(id_);
}

}
