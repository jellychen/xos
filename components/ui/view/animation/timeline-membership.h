/**
 * @file timeline-membership.h
 * @brief Non-owning reverse links for retiring individual targets of a shared timeline.
 */

#ifndef NXR_UI_VIEW_ANIMATION_TIMELINE_MEMBERSHIP_H
#define NXR_UI_VIEW_ANIMATION_TIMELINE_MEMBERSHIP_H

#include "timeline-entry.h"
#include "animation-handle.h"

#include <vector>

namespace XOS::UI::Detail {

struct TimelineMembership;

/**
 * @brief One contiguous allocation for all target links. Links never outlive their owning track.
 */
struct TimelineMembership {
    /**
     * @brief Initialize the timeline membership with the supplied count.
     * @param count Number of entries in the range.
     */
    explicit TimelineMembership(std::size_t count) : entries_(count), remaining_(count) {
    }

    /**
     * @brief Prevent copying of the timeline membership instance.
     */
    TimelineMembership(const TimelineMembership&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    TimelineMembership& operator=(const TimelineMembership&) = delete;

    /**
     * @brief Release the resources retained by the timeline membership instance.
     */
    ~TimelineMembership() {
        for (auto& entry : entries_) {
            if (entry.previous_) {
                entry.Unlink();
            }
        }
    }

    /**
     * @brief Scheduled animations associated with this playback.
     */
    std::vector<TimelineEntry> entries_;

    /**
     * @brief Number of outstanding timeline entries.
     */
    std::size_t remaining_;

    /**
     * @brief Shared playback state for grouped animations.
     */
    AnimationHandle playback_;
};

/**
 * @brief Release the target and stop playback when the track has no owners.
 */
inline void TimelineEntry::Retire() noexcept {
    Unlink();
    if (--group_->remaining_ == 0) {
        /*
         * Cancellation can destroy this entry and its whole group synchronously.
         */
        const auto handle = group_->playback_;
        handle.Stop();
    }
}

}

#endif
