/**
 * @file timeline-entry.h
 * @brief Maintain a non-owning reverse link from a timeline target to its track.
 */

#ifndef XOS_UI_VIEW_ANIMATION_TIMELINE_ENTRY_H
#define XOS_UI_VIEW_ANIMATION_TIMELINE_ENTRY_H

namespace XOS::UI::Detail {

struct TimelineMembership;

/**
 * @brief Maintain a non-owning reverse link from a timeline target to its track.
 */
struct TimelineEntry {
    /**
     * @brief State retained to restore or compare the preceding update.
     */
    TimelineEntry** previous_ = nullptr;

    /**
     * @brief Next used by the timeline entry.
     */
    TimelineEntry* next_ = nullptr;

    /**
     * @brief Group used by the timeline entry.
     */
    TimelineMembership* group_ = nullptr;

    /**
     * @brief Insert this target in the timeline's reverse lookup list.
     * @param head Head.
     * @param group Group.
     */
    void Link(TimelineEntry*& head, TimelineMembership& group) noexcept {
        group_    = &group;
        previous_ = &head;
        next_     = head;
        if (next_) {
            next_->previous_ = &next_;
        }
        head = this;
    }

    /**
     * @brief Remove the reverse link without destroying the containing track.
     */
    void Unlink() noexcept {
        *previous_ = next_;
        if (next_) {
            next_->previous_ = previous_;
        }
        previous_ = nullptr;
    }

    /**
     * @brief Release the target and stop playback when the track has no owners.
     */
    void Retire() noexcept;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_ANIMATION_TIMELINE_ENTRY_H
