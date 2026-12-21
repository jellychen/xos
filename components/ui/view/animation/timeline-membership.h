/** Non-owning reverse links for retiring individual targets of a shared timeline. */
#ifndef NXR_UI_VIEW_ANIMATION_TIMELINE_MEMBERSHIP_H
#define NXR_UI_VIEW_ANIMATION_TIMELINE_MEMBERSHIP_H

#include "animation-handle.h"

#include <vector>

namespace XOS::UI::Detail {

struct TimelineMembership;

struct TimelineEntry {
    TimelineEntry** previous_ = nullptr;
    TimelineEntry* next_ = nullptr;
    TimelineMembership* group_ = nullptr;

    void Link(TimelineEntry*& head, TimelineMembership& group) noexcept {
        group_ = &group;
        previous_ = &head;
        next_ = head;
        if (next_) next_->previous_ = &next_;
        head = this;
    }

    void Unlink() noexcept {
        *previous_ = next_;
        if (next_) next_->previous_ = previous_;
        previous_ = nullptr;
    }

    void Retire() noexcept;
};

// One contiguous allocation for all target links. Links never outlive their owning track.
struct TimelineMembership {
    explicit TimelineMembership(std::size_t count) : entries_(count), remaining_(count) {}
    TimelineMembership(const TimelineMembership&) = delete;
    TimelineMembership& operator=(const TimelineMembership&) = delete;
    ~TimelineMembership() {
        for (auto& entry : entries_) {
            if (entry.previous_) entry.Unlink();
        }
    }

    std::vector<TimelineEntry> entries_;
    std::size_t remaining_;
    AnimationHandle playback_;
};

inline void TimelineEntry::Retire() noexcept {
    Unlink();
    if (--group_->remaining_ == 0) {
        // Cancellation can destroy this entry and its whole group synchronously.
        const auto handle = group_->playback_;
        handle.Stop();
    }
}

}

#endif
