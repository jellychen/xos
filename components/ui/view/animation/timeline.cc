/**
 * @file timeline.cc
 * @brief Compiles scheduled clips and applies one sample per animated property and target.
 */

#include "timeline.h"

#include "animation-timeline.h"
#include "timeline-membership.h"
#include "animation-tween.h"
#include "../base/element.h"

#include <algorithm>
#include <charconv>
#include <unordered_map>
#include <utility>

namespace XOS::UI {
namespace {

constexpr auto kTimelineLimit = std::chrono::hours(24);

/**
 * @brief Find the offset operator in a relative position expression.
 * @param position Full expression or proposed label name.
 * @return Character index of the operator, or npos when absent.
 */
std::size_t FindOffsetOperator(std::string_view position) noexcept {
    return std::min(position.find("+="), position.find("-="));
}

/**
 * @brief Calculate the number of start intervals from the selected origin.
 * @param index Zero-based position in the supplied target order.
 * @param count Number of targets, greater than zero.
 * @param origin Position of the first group to play.
 * @return Distance in intervals from the origin, with both middle targets starting together.
 */
std::size_t StaggerDistance(std::size_t index, std::size_t count, Stagger::Origin origin) noexcept {
    switch (origin) {
    case Stagger::Origin::CENTER:
        return std::max(index, (count - 1) / 2) - std::min(index, count / 2);
    case Stagger::Origin::LAST:  return count - 1 - index;
    case Stagger::Origin::FIRST: return index;
    }
    return index;
}

/**
 * @brief Resolve one component's clip list at a shared timeline position.
 */
class PlaybackTarget final {
public:

    /**
     * @brief Bind a compiled sequence without retaining its component.
     * @param target Weak reference identifying the component to sample.
     */
    explicit PlaybackTarget(const std::weak_ptr<Element>& target) noexcept : target_(target) {
    }

    /**
     * @brief Compile one clip from the earlier clips' pose at its start time.
     * @param base Base properties before the timeline began.
     * @param values Explicit endpoints supplied for this clip.
     * @param options Local playback settings.
     * @param position Offset from the origin before the local delay.
     * @param compile Prepare interpolation for the resolved starting pose.
     */
    void Append(
        const Detail::AnimationPose& base,
        const AnimationValues&       values,
        AnimationOptions             options,
        std::chrono::milliseconds    position,
        const auto&                  compile) {
        if (values.HasOpacity() && !base_.opacity_) {
            base_.opacity_ = base.opacity_;
        }
        if (values.HasTransform() && !base_.transform_) {
            base_.transform_ = base.transform_;
        }
        if (values.HasWidth() && !base_.width_) {
            base_.width_ = base.width_;
        }
        if (values.HasHeight() && !base_.height_) {
            base_.height_ = base.height_;
        }
        options.autoplay_ = true;
        const Detail::AnimationTimeline timing(
            Detail::AnimationTween::GetTiming(values, options),
            Window::Clock::time_point{} + position);
        auto tween = compile(Sample(timing.GetStart()));
        if (first_) {
            additional_.push_back({timing, std::move(tween)});
        } else {
            first_.emplace(timing, std::move(tween));
        }
        end_ = std::max(end_, timing.GetStart() + options.duration_ * options.iterations_);
    }

    /**
     * @brief Read the first sample time in the compiled clip sequence.
     * @return Offset of the earliest clip, including its delay.
     * @pre At least one clip has been appended.
     */
    [[nodiscard]] Window::Clock::time_point GetStart() const noexcept {
        return first_->timing_.GetStart();
    }

    /**
     * @brief Test whether sampling this frame will settle the component's sequence.
     * @param now Current logical timeline time.
     * @return True when all clips have reached their endpoints.
     */
    [[nodiscard]] bool IsFinished(Window::Clock::time_point now) const noexcept {
        return now >= end_;
    }

    /**
     * @brief Resolve the weak component reference for an eligible frame.
     * @return Temporary strong ownership, or null if the component has expired.
     */
    [[nodiscard]] std::shared_ptr<Element> LockTarget() const noexcept {
        return target_.lock();
    }

    /**
     * @brief Apply an eligible component's sampled properties on the current frame.
     * @param target Live component resolved by the timing owner.
     * @param now Logical time at or after the component's first clip.
     */
    void Apply(Element& target, Window::Clock::time_point now) const {
        if (additional_.empty()) {
            Detail::AnimationPose values;
            first_->tween_.Sample(values, first_->timing_.Sample(now, true)->progress_);
            Detail::AnimationTween::Apply(target, values);
            return;
        }
        Detail::AnimationTween::Apply(target, Sample(now));
    }

    /**
     * @brief Restore the animated properties when seeking before this target's first clip.
     * @param target Live component in the timing subtree.
     */
    void Restore(Element& target) const {
        Detail::AnimationTween::Apply(target, base_);
    }

    /**
     * @brief Apply the latest-starting clip for each property at the requested time.
     * @param now Position on the logical clock driving the entire program.
     * @return Resolved values for the properties owned by this target's clips.
     */
    [[nodiscard]] Detail::AnimationPose Sample(Window::Clock::time_point now) const noexcept {
        Detail::AnimationPose values;
        auto end = std::ranges::upper_bound(additional_, now, {}, [](const Segment& segment) {
            return segment.timing_.GetStart();
        });
        while (end != additional_.begin() &&
               ((!values.opacity_ && base_.opacity_) || (!values.transform_ && base_.transform_) ||
                (!values.width_ && base_.width_) || (!values.height_ && base_.height_))) {
            const auto& segment = *--end;
            if (const auto sample = segment.timing_.Sample(now, true)) {
                segment.tween_.Sample(values, sample->progress_);
            }
        }
        if (first_) {
            if (const auto sample = first_->timing_.Sample(now, true)) {
                first_->tween_.Sample(values, sample->progress_);
            }
        }
        if (!values.width_) {
            values.width_ = base_.width_;
        }
        if (!values.height_) {
            values.height_ = base_.height_;
        }
        if (!values.opacity_) {
            values.opacity_ = base_.opacity_;
        }
        if (!values.transform_) {
            values.transform_ = base_.transform_;
        }
        return values;
    }

private:

    /**
     * @brief One resolved clip with a cached property interpolator.
     */
    struct Segment {
        /**
         * @brief Playback timing relative to the start of the whole program.
         */
        Detail::AnimationTimeline timing_;

        /**
         * @brief Resolved path from the start pose to the clip's destination.
         */
        Detail::AnimationTween tween_;
    };

    /**
     * @brief Weak component reference used only while a clip can affect its properties.
     */
    std::weak_ptr<Element> target_;

    /**
     * @brief Latest clip endpoint relative to the timeline origin.
     */
    Window::Clock::time_point end_{};

    /**
     * @brief Inline first clip for components with a single animation in the timeline.
     */
    std::optional<Segment> first_;

    /**
     * @brief Remaining clips in stable start-time order.
     */
    std::vector<Segment> additional_;

    /**
     * @brief Original values for animated fields needed before their first clip starts.
     */
    Detail::AnimationPose base_;
};

}

/**
 * @brief Check that a target still belongs to the same timing subtree.
 * @param target Proposed target, or null when the weak reference expired.
 * @param clock Root of the timing subtree.
 * @return True for the clock itself or one of its descendants.
 */
bool Timeline::Contains(const Element* target, const Element& clock) noexcept {
    for (auto* node = target; node; node = node->GetParent()) {
        if (node == &clock) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Bind the builder to a native timing subtree without retaining it.
 * @param clock Shared element that drives playback.
 */
Timeline::Timeline(Element& clock) noexcept : clock_(clock.weak_from_this()) {
}

/**
 * @brief Stage a clip and advance the default append cursor.
 * @param target Component to animate.
 * @param values Typed property endpoints.
 * @param options Finite per-clip playback options.
 * @param position Optional absolute time before applying the clip's own delay.
 * @return This builder for fluent configuration.
 */
Timeline& Timeline::Add(
    Element&                                 target,
    const AnimationValues&                   values,
    const AnimationOptions&                  options,
    std::optional<std::chrono::milliseconds> position) {
    Element* targets[] = {&target};
    return Add(targets, values, options, {}, position);
}

/**
 * @brief Stage a batch using a single base position and advance past its latest clip.
 * @param targets Borrowed ordered components to animate.
 * @param values Typed property endpoints shared by the batch.
 * @param options Finite per-target playback options.
 * @param stagger Offset between target starts and its origin.
 * @param position Optional absolute position before applying per-target delays.
 * @return This builder for fluent configuration.
 */
Timeline& Timeline::Add(
    std::span<Element* const>                targets,
    const AnimationValues&                   values,
    const AnimationOptions&                  options,
    Stagger                                  stagger,
    std::optional<std::chrono::milliseconds> position) {
    if (targets.empty()) {
        return *this;
    }
    const auto at = position.value_or(duration_);
    if (!valid_ || !values.IsValid() || !Detail::AnimationTimeline::IsValid(options) ||
        options.iterations_ == 0 || at.count() < 0 || at > kTimelineLimit ||
        stagger.interval_.count() < 0 || std::ranges::any_of(targets, [](const Element* target) {
            return !target || target->weak_from_this().expired();
        })) {
        valid_ = false;
        return *this;
    }

    /*
     * Bound the furthest clip before multiplying the interval by its distance.
     */
    const auto batchEnd = at + options.delay_ + options.duration_ * options.iterations_;
    const auto count    = targets.size();
    const auto furthest = std::max(
        StaggerDistance(0, count, stagger.origin_),
        StaggerDistance(count - 1, count, stagger.origin_));
    if (batchEnd > kTimelineLimit ||
        (stagger.interval_.count() > 0 &&
         std::cmp_greater(furthest, (kTimelineLimit - batchEnd) / stagger.interval_))) {
        valid_ = false;
        return *this;
    }
    const auto offset = [&](std::size_t distance) {
        return stagger.interval_ * static_cast<std::chrono::milliseconds::rep>(distance);
    };

    /*
     * Keep the input order for equal starts, which also defines the order of repeated targets.
     */
    if (count > clips_.capacity()) {
        clips_.reserve(clips_.size() + count);
    }
    const auto batch = batches_.size();
    batches_.push_back({values, options});
    for (std::size_t index = 0; index < count; ++index) {
        clips_.push_back({
            targets[index]->weak_from_this(),
            batch,
            at + offset(StaggerDistance(index, count, stagger.origin_)),
        });
    }
    previous_start_ = at;
    previous_end_   = batchEnd + offset(furthest);
    duration_       = std::max(duration_, previous_end_);
    return *this;
}

/**
 * @brief Resolve a position expression before staging a clip or batch.
 * @param targets Ordered components to animate.
 * @param values Typed endpoints shared by the batch.
 * @param options Finite per-target timing.
 * @param stagger Offset between target starts.
 * @param position Named or relative position expression.
 * @return This builder for fluent configuration.
 */
Timeline& Timeline::AddAt(
    std::span<Element* const> targets,
    const AnimationValues&    values,
    const AnimationOptions&   options,
    Stagger                   stagger,
    std::string_view          position) {
    if (targets.empty() || !valid_) {
        return *this;
    }
    if (const auto at = ResolvePosition(position)) {
        return Add(targets, values, options, stagger, at);
    }
    valid_ = false;
    return *this;
}

/**
 * @brief Register a named position for subsequent clips.
 * @param name Label without position operators.
 * @param position Absolute time, with the current end used when absent.
 * @return This builder for fluent configuration.
 */
Timeline& Timeline::Label(
    std::string_view                         name,
    std::optional<std::chrono::milliseconds> position) {
    const auto at = position.value_or(duration_);
    if (name.empty() || name.starts_with('<') || FindOffsetOperator(name) != name.npos ||
        at.count() < 0 || at > kTimelineLimit) {
        valid_ = false;
    } else if (valid_) {
        labels_.insert_or_assign(std::string(name), at);
    }
    return *this;
}

/**
 * @brief Parse an integer millisecond offset relative to an optional anchor.
 * @param position Expression anchored to the timeline, the previous batch, or a label.
 * @return Resolved time within the supported range, or empty for malformed input.
 */
std::optional<std::chrono::milliseconds> Timeline::ResolvePosition(
    std::string_view position) const {
    const auto offsetAt = FindOffsetOperator(position);
    const auto anchor   = position.substr(0, offsetAt);
    auto       time     = duration_;
    if (anchor == "<<") {
        time = previous_start_;
    } else if (anchor == "<") {
        time = previous_end_;
    } else if (!anchor.empty()) {
        const auto label = labels_.find(anchor);
        if (label == labels_.end()) {
            return std::nullopt;
        }
        time = label->second;
    } else if (position.empty()) {
        return std::nullopt;
    }
    if (offsetAt == position.npos) {
        return time;
    }

    const auto                      number = position.substr(offsetAt + 2);
    const auto*                     end    = number.data() + number.size();
    std::chrono::milliseconds::rep  count{};
    const auto                      result = std::from_chars(number.data(), end, count);
    const std::chrono::milliseconds delta(count);
    const bool                      subtract = position[offsetAt] == '-';
    if (result.ec != std::errc{} || result.ptr != end || number.starts_with('-') ||
        delta > (subtract ? time : kTimelineLimit - time)) {
        return std::nullopt;
    }
    return subtract ? time - delta : time + delta;
}

/**
 * @brief Read the builder's current end position.
 * @return Duration in milliseconds.
 */
std::chrono::milliseconds Timeline::GetDuration() const noexcept {
    return duration_;
}

/**
 * @brief Compile and begin playing all staged clips.
 * @param complete Optional callback for completion of the whole sequence.
 * @return Handle to the group playback.
 */
AnimationHandle Timeline::Play(std::function<void(Element&)> complete) {
    return Start(true, std::move(complete));
}

/**
 * @brief Compile and stage playback to be started through the returned handle.
 * @param complete Optional callback for completion of the whole sequence.
 * @return Staged group handle.
 */
AnimationHandle Timeline::Prepare(std::function<void(Element&)> complete) {
    return Start(false, std::move(complete));
}

/**
 * @brief Compile all clips into one native animation registry entry.
 * @param autoplay Whether to request playback immediately.
 * @param complete Optional callback for completion of the whole sequence.
 * @return Handle to the group playback.
 */
AnimationHandle Timeline::Start(bool autoplay, std::function<void(Element&)> complete) {
    const auto clock = clock_.lock();
    if (!valid_ || !clock || !clock->CanStartAnimation() || clips_.empty()) {
        return {};
    }
    std::vector<const Clip*> ordered;
    ordered.reserve(clips_.size());
    for (const auto& clip : clips_) {
        ordered.push_back(&clip);
    }
    const auto start = [&](const Clip* clip) {
        return clip->position_ + batches_[clip->batch_].options_.delay_;
    };
    if (!std::ranges::is_sorted(ordered, {}, start)) {
        std::ranges::stable_sort(ordered, {}, start);
    }

    /*
     * Consecutive targets of the same keyframed batch often start from the same pose.
     * Their immutable compiled curves can share storage after the builder is destroyed.
     */
    std::optional<Detail::AnimationTween> sharedTween;
    const Detail::TimelineClipSettings*   sharedBatch = nullptr;
    Detail::AnimationPose                 sharedPose;

    std::unordered_map<const Element*, std::size_t> targetIndices;
    std::vector<PlaybackTarget>                     tracks;
    for (const auto* clip : ordered) {
        const auto target = clip->target_.lock();
        if (!Contains(target.get(), *clock) || !target->CanStartAnimation()) {
            return {};
        }
        const auto base = target->CaptureAnimationPose(batches_[clip->batch_].values_);

        /*
         * The first clip fixes the start and preserves target order for equal starts.
         */
        const auto [entry, inserted] = targetIndices.try_emplace(target.get(), tracks.size());
        if (inserted) {
            tracks.emplace_back(clip->target_);
        }
        const auto& batch   = batches_[clip->batch_];
        const auto  compile = [&](const Detail::AnimationPose& pose) {
            if (batch.values_.keyframes_.GetFrames().empty()) {
                return Detail::AnimationTween(pose, batch.values_, batch.options_.easing_);
            }
            if (sharedBatch != &batch || pose.opacity_ != sharedPose.opacity_ ||
                pose.transform_ != sharedPose.transform_ || pose.width_ != sharedPose.width_ ||
                pose.height_ != sharedPose.height_) {
                sharedTween.emplace(pose, batch.values_, batch.options_.easing_);
                sharedBatch = &batch;
                sharedPose  = pose;
            }
            return *sharedTween;
        };
        tracks[entry->second].Append(base, batch.values_, batch.options_, clip->position_, compile);
    }

    std::vector<std::size_t> active;
    active.reserve(tracks.size());

    const auto firstSample = std::chrono::duration_cast<std::chrono::milliseconds>(
        tracks.front().GetStart().time_since_epoch());
    auto members = std::make_shared<Detail::TimelineMembership>(tracks.size());
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        const auto target = tracks[i].LockTarget();
        members->entries_[i].Link(target->timeline_entry_, *members);
    }
    const auto id = clock->RegisterAnimation(
        {.duration_ = duration_, .easing_ = Easing{}, .autoplay_ = autoplay},
        [members,
         tracks   = std::move(tracks),
         active   = std::move(active),
         next     = std::size_t{},
         last     = Window::Clock::time_point{},
         duration = duration_](Element& owner, double progress) mutable {
            const auto offset = std::chrono::round<Window::Clock::duration>(
                std::chrono::duration<double, std::milli>(duration.count() * progress));
            const auto now = Window::Clock::time_point{} + offset;
            if (now < last) {
                /*
                 * Restore only targets crossed by this rewind. Future untouched targets stay idle.
                 */
                while (next != 0 && tracks[next - 1].GetStart() > now) {
                    --next;
                    if (!members->entries_[next].previous_) {
                        continue;
                    }
                    const auto& track  = tracks[next];
                    const auto  target = track.LockTarget();
                    if (Contains(target.get(), owner)) {
                        track.Restore(*target);
                    }
                }
                active.clear();
                next = 0;
            }
            last = now;

            /*
             * An overdue or explicitly completed timeline still samples every crossed endpoint.
             */
            while (next < tracks.size() && tracks[next].GetStart() <= now) {
                if (members->entries_[next].previous_) {
                    active.push_back(next);
                }
                ++next;
            }
            std::erase_if(active, [&](std::size_t index) {
                if (!members->entries_[index].previous_) {
                    return true;
                }
                const auto& track  = tracks[index];
                const auto  target = track.LockTarget();
                if (!target) {
                    return true;
                }
                if (Contains(target.get(), owner)) {
                    track.Apply(*target, now);
                }
                return track.IsFinished(now);
            });
        },
        std::move(complete),
        firstSample);
    if (id == 0) {
        return {};
    }
    const auto handle   = AnimationHandle(clock_, id);
    members->playback_  = handle;
    const auto previous = std::exchange(playback_, handle);
    previous.Cancel();
    clock->AnnounceAnimation(id);
    return handle;
}

/**
 * @brief Construct a fluent timeline builder.
 * @param clock Shared ancestor driving native timing.
 * @return New empty builder.
 */
Timeline CreateTimeline(Element& clock) noexcept {
    return Timeline(clock);
}

/**
 * @brief Run an ordered batch of animations using one timing owner and playback handle.
 * @param clock Shared ancestor driving native timing.
 * @param targets Borrowed ordered components to animate.
 * @param values Explicit endpoints shared by the batch.
 * @param options Per-target timing and group autoplay.
 * @param stagger Offset between start groups and its origin.
 * @param complete Optional group completion callback.
 * @return Group handle, or an empty handle when the batch cannot play.
 */
AnimationHandle Animate(
    Element&                      clock,
    std::span<Element* const>     targets,
    const AnimationValues&        values,
    const AnimationOptions&       options,
    Stagger                       stagger,
    std::function<void(Element&)> complete) {
    auto timeline = CreateTimeline(clock);
    timeline.Add(targets, values, options, stagger);
    return options.autoplay_ ? timeline.Play(std::move(complete))
                             : timeline.Prepare(std::move(complete));
}

}
