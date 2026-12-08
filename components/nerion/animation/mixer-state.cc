/**
 * @file mixer-state.cc
 * @brief Schedule actions and publish the weighted scene pose on the submission thread.
 */

#include "mixer-state.h"
#include "sampling.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

using Property = AnimationTrack::Property;

/**
 * @brief Transform accumulator order used by every node.
 */
constexpr std::array kTransforms{Property::POSITION, Property::ROTATION, Property::SCALE};

/**
 * @brief Check that one track has a complete sequence of samples and optional tangents.
 * @param track Source track before registration.
 * @param keyCount Total number of packed values in its selected storage.
 * @param components Number of entries stored per keyframe value group.
 * @throws std::invalid_argument For malformed keyframe times or a partial value group.
 */
void ValidateTrack(const AnimationTrack& track, std::size_t keyCount, std::size_t components) {
    const auto groups = track.interpolation_ == AnimationTrack::Interpolation::CUBIC_SPLINE ? 3 : 1;
    const auto stride = components * groups;
    // Repeated timestamps still encode their incoming and outgoing values.
    if (stride == 0 || keyCount % stride || keyCount / stride != track.times_.size() ||
        !std::ranges::is_sorted(track.times_) ||
        std::ranges::any_of(track.times_, [](float time) { return !std::isfinite(time); })) {
        throw std::invalid_argument("Invalid animation track timestamps or key count");
    }
}

/**
 * @brief Convert unwrapped, signed mixer time to a clip-local repeating sample time.
 * @param time Current finite mixer clock in seconds.
 * @param action Playing clip and the mixer clock at which it was started.
 * @return Wrapped time in seconds, or zero for a stationary clip.
 */
float LocalTime(double time, const Playback& action) noexcept {
    const double duration = action.clip_->duration_;
    if (duration == 0) {
        return 0;
    }
    // Reducing separately avoids overflow when finite time and start have opposite signs.
    const auto delta = time - action.start_;
    auto local = std::isfinite(delta) ? std::fmod(delta, duration) :
        std::fmod(std::fmod(time, duration) - std::fmod(action.start_, duration), duration);
    return static_cast<float>(local < 0 ? local + duration : local);
}

}  // namespace

/**
 * @brief Reuse action state across repeated calls to ClipAction.
 * @param clip Immutable animation clip shared by action handles.
 * @return Shared state owned by the caller and retained by the mixer while playing.
 */
std::shared_ptr<Playback> MixerState::Bind(const std::shared_ptr<const AnimationClip>& clip) {
    if (!clip || !std::isfinite(clip->duration_) || clip->duration_ < 0) {
        throw std::invalid_argument("An animation action requires a finite clip duration");
    }
    if (const auto found = cache_.find(clip.get()); found != cache_.end()) {
        if (auto existing = found->second.lock()) {
            return existing;
        }
    }
    std::erase_if(cache_, [](const auto& entry) { return entry.second.expired(); });
    auto state   = std::make_shared<Playback>();
    state->clip_ = clip;
    cache_.emplace(clip.get(), state);
    return state;
}

/**
 * @brief Bind tracks to existing accumulators or capture a new property baseline.
 * @param action Playback selected by the user.
 */
void MixerState::Activate(const std::shared_ptr<Playback>& action) {
    if (action->active_) {
        return;
    }
    action->bindings_.reserve(action->clip_->tracks_.size());
    active_.push_back(action);
    try {
        for (const auto& track : action->clip_->tracks_) {
            Playback::Binding binding;
            if (!track.times_.empty()) {
                if (track.property_ == Property::MORPH_WEIGHTS) {
                    if (const auto morph = track.morph_.lock()) {
                        const auto weights = morph->Values();
                        const auto indices = std::span{track.morph_indices_};
                        const auto width   = indices.empty() ? weights.size() : indices.size();
                        if (width > weights.size() || std::ranges::any_of(indices, [&](auto i) {
                                return i >= weights.size();
                            })) {
                            throw std::invalid_argument("Morph animation refers to an unknown target");
                        }
                        ValidateTrack(track, track.weight_keys_.size(), width);
                        auto& slot = morphs_[track.morph_];
                        slot.Claim(weights, indices);
                        binding = &slot;
                    }
                } else if (const auto node = track.node_.lock()) {
                    const auto property = std::ranges::find(kTransforms, track.property_);
                    if (property == kTransforms.end()) {
                        throw std::invalid_argument("Unknown animation transform property");
                    }
                    ValidateTrack(track, track.keys_.size(), 1);
                    auto& slot = transforms_[track.node_][property - kTransforms.begin()];
                    slot.Claim(*node, track.property_);
                    binding = &slot;
                }
            }
            // Keep positional alignment even if a borrowed scene object has already expired.
            action->bindings_.push_back(binding);
        }
    } catch (...) {
        // An incomplete activation has not written any properties. Release all earlier claims.
        Unbind(*action);
        active_.pop_back();
        // Discard baselines belonging only to the failed action so a retry can capture edits.
        std::erase_if(transforms_, [](auto& entry) {
            for (auto& slot : entry.second) {
                slot.captured_ = slot.users_ != 0;
            }
            return std::ranges::none_of(entry.second, &TransformBlend::users_);
        });
        std::erase_if(morphs_, [](auto& entry) {
            for (auto& slot : entry.second.slots_) {
                if (slot.users_ == 0) {
                    slot.original_.reset();
                }
            }
            return std::ranges::none_of(entry.second.slots_, &MorphBlendSlot::users_);
        });
        throw;
    }
    action->start_  = time_;
    action->active_ = true;
}

/**
 * @brief Release the registered tracks before removing an action from the active list.
 * @param action Clip state holding one accumulator reference per bound track.
 */
void MixerState::Unbind(Playback& action) noexcept {
    for (std::size_t i = 0; i < action.bindings_.size(); ++i) {
        const auto& binding = action.bindings_[i];
        if (const auto* transform = std::get_if<TransformBlend*>(&binding)) {
            --(*transform)->users_;
        } else if (const auto* morph = std::get_if<MorphBlend*>(&binding)) {
            (*morph)->Release(action.clip_->tracks_[i].morph_indices_);
        }
    }
    action.bindings_.clear();
    action.fade_.reset();
    action.active_ = false;
}

/**
 * @brief Activate an action and publish the initial sample.
 * @param action Action belonging to this timeline.
 * @param together Retain existing actions. False retains the legacy one-clip Play behavior.
 */
void MixerState::Play(const std::shared_ptr<Playback>& action, bool together) {
    Activate(action);
    if (!together) {
        // Bind the incoming clip first so overlapping properties keep a common rest value.
        std::erase_if(active_, [&](const auto& current) {
            if (current == action) {
                return false;
            }
            Unbind(*current);
            return true;
        });
        time_          = 0;
        action->start_ = 0;
        action->fade_.reset();
    }
    Sample();
}

/**
 * @brief Stop and restore unclaimed properties without advancing the timeline.
 * @param action Playback to remove if it is active.
 */
void MixerState::Stop(const std::shared_ptr<Playback>& action) {
    if (action->active_) {
        Unbind(*action);
        std::erase(active_, action);
        Sample();
    }
}

/**
 * @brief Crossfade the action weights without changing either action's playback speed.
 * @param source Outgoing action already bound to this timeline.
 * @param target Incoming action, optionally already running.
 * @param duration Interval length in seconds.
 */
void MixerState::CrossFade(
    const std::shared_ptr<Playback>& source,
    const std::shared_ptr<Playback>& target,
    double                           duration) {
    if (!source->active_ || source == target) {
        throw std::invalid_argument("A crossfade requires a running source and distinct target");
    }
    const float targetStart = target->active_ ? target->Multiplier(time_) : 0;
    Activate(target);
    // Start from the current multipliers so interrupting a fade does not snap the pose.
    source->fade_ = Fade{time_, duration, source->Multiplier(time_), 0};
    target->fade_ = Fade{time_, duration, targetStart, 1};
    Sample();
}

/**
 * @brief Advance or seek the shared clock, then evaluate a complete pose.
 * @param time Finite unwrapped time in seconds.
 */
void MixerState::SetTime(double time) {
    if (!std::isfinite(time)) {
        throw std::invalid_argument("Animation time must be finite");
    }
    time_ = time;
    Sample();
}

/**
 * @brief Apply weighted values using fixed bindings and one commit per live property.
 */
void MixerState::Sample() {
    for (auto& entry : transforms_) {
        for (auto& slot : entry.second) {
            slot.weight_ = 0;
        }
    }
    for (auto& entry : morphs_) {
        for (auto& slot : entry.second.slots_) {
            slot.weight_ = 0;
        }
    }
    for (const auto& action : active_) {
        const double weight = double(action->weight_) * action->Multiplier(time_);
        if (weight == 0) {
            // An evaluated fade can be revisited without rebinding its authored rest values.
            continue;
        }
        const auto time = LocalTime(time_, *action);
        for (std::size_t i = 0; i < action->bindings_.size(); ++i) {
            const auto& binding = action->bindings_[i];
            const auto& track   = action->clip_->tracks_[i];
            if (const auto* transform = std::get_if<TransformBlend*>(&binding)) {
                (*transform)->Add(track.property_, SampleTransform(track, time), weight);
            } else if (const auto* morph = std::get_if<MorphBlend*>(&binding)) {
                const auto width = track.morph_indices_.empty() ? (*morph)->slots_.size()
                                                                : track.morph_indices_.size();
                std::array<float, MorphWeights::capacity_> values;
                const auto sample = std::span{values}.first(width);
                SampleMorph(track, time, sample);
                (*morph)->Add(sample, track.morph_indices_, weight);
            }
        }
    }

    std::erase_if(transforms_, [](auto& entry) {
        auto& slots = entry.second;
        if (const auto node = entry.first.lock()) {
            for (std::size_t i = 0; i < kTransforms.size(); ++i) {
                slots[i].Commit(*node, kTransforms[i]);
            }
        }
        // Active tracks still hold accumulator pointers even when the scene object expired.
        return std::ranges::none_of(slots, &TransformBlend::users_);
    });
    std::erase_if(morphs_, [](auto& entry) {
        if (const auto weights = entry.first.lock()) {
            return !entry.second.Commit(*weights);
        }
        return std::ranges::none_of(entry.second.slots_, &MorphBlendSlot::users_);
    });
}

}  // namespace XOS::Nerion::Detail
