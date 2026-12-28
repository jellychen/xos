/**
 * @file stroke-queue.h
 * @brief Stream one captured gesture into a single undo transaction.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_AIO_STROKE_QUEUE_H
#define APP_SR3D_COMPONENTS_ACT_AIO_STROKE_QUEUE_H

#include "app/sr3d/event/command.h"
#include "app/sr3d/event/sculpt.h"
#include <utility>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <vector>

namespace XOS::Sr3d::Detail {
/** @brief Window-local bounded sample buffer with one replaceable preview. */
class StrokeQueue final {
public:

    /** @brief Capture a sample without waiting for mesh work or display. */
    void Push(const SculptInput& input);
    /** @brief True once release has reached this queue, even while the worker is catching up. */
    [[nodiscard]] bool Closed() const;

    /**
     * @brief Order brush edits and history behind the exact pen-up that preceded them.
     * @param command Brush option or document history command.
     * @param value Integer action payload.
     * @return True for a supported action recorded after release on the UI thread.
     */
    [[nodiscard]] bool AfterRelease(Command command, int value);

    /**
     * @brief Read ordered window actions on the UI thread only.
     * @return Borrowed commands valid until the queue is changed or destroyed.
     */
    [[nodiscard]] const auto& Actions() const noexcept {
        return actions_;
    }

    /** @brief Consume successive modifier segments in order without publishing partial history. */
    [[nodiscard]] SculptResult Run(
        const std::shared_ptr<const Cage>&       cage,
        const SculptResult&                      original,
        const SculptSettings&                    primary,
        const SculptSettings&                    smooth,
        const std::function<void(SculptResult)>& preview,
        std::stop_token                          stop,
        SculptCache*                             cache);
    /** @brief Return true only when a new notification is needed. */
    bool Stage(SculptResult frame);
    /** @brief Drain the mailbox on the UI thread, or clear after a rejected notification. */
    [[nodiscard]] SculptResult Take();

private:

    mutable std::mutex          mutex_;
    /**
     * @brief UI-thread commands. The mesh worker reads only the separate ray buffer.
     */
    std::vector<std::pair<Command, int>> actions_;
    std::condition_variable_any ready_;
    std::deque<SculptInput>     rays_;
    bool                        closed_ = false;
    SculptResult                frame_;
    std::optional<SculptInput>  Next(std::stop_token stop);
};
}
#endif
