/**
 * @file thread.h
 * @brief A tab may own multiple individually resumable conversations.
 */

#ifndef APP_SR3D_AI_THREAD_H
#define APP_SR3D_AI_THREAD_H

#include "turn.h"
#include "common/thread/stop-token.h"

#include <deque>

namespace XOS::Sr3d::Detail::Ai {

/**
 * @brief UI reparenting never changes the identity or the running request of a thread.
 */
struct Thread {
    /**
     * @brief Document-local identifier that remains stable when history is reordered.
     */
    Id id_{};

    /**
     * @brief Bounded history in chronological order with at most one active tail.
     */
    std::deque<Turn> turns_;

    /**
     * @brief Unsent text retained across placement and conversation changes.
     */
    std::string draft_;

    /**
     * @brief Optional image belonging only to this prompt.
     */
    std::optional<Attachment> image_;

    /**
     * @brief Static localization key for an attachment error, empty on success.
     */
    std::string_view image_error_;

    /**
     * @brief Selection start in the native text field coordinate system.
     */
    std::size_t anchor_{};

    /**
     * @brief Active end of the saved selection, preserving its direction.
     */
    std::size_t caret_{};

    /**
     * @brief Vertical transcript offset in logical points.
     */
    float scroll_{};

    /**
     * @brief Expected network completion ID, zero while idle.
     */
    Id request_{};

    /**
     * @brief Cancellation source shared by all requests in the active turn.
     */
    Common::StopSource stop_;

    /**
     * @brief Check whether an unused draft can be discarded.
     * @return True only when no turn, draft text or image would be lost.
     */
    [[nodiscard]] bool Empty() const noexcept {
        return turns_.empty() && draft_.empty() && !image_;
    }

    /**
     * @brief Inspect the last turn without scanning the transcript.
     * @return True if a completion is still pending.
     */
    [[nodiscard]] bool Busy() const noexcept {
        return !turns_.empty() && turns_.back().status_ == Status::IN_PROGRESS;
    }

    /**
     * @brief Choose the first prompt or current draft for the history row.
     * @return Borrowed label, empty for an image-only conversation.
     */
    [[nodiscard]] const std::string& Title() const noexcept {
        return turns_.empty() ? draft_ : turns_.front().items_.front().text_;
    }
};

}

#endif
