/**
 * @file drag-drop.h
 * @brief Transfer application-owned payloads between participating views during a drag.
 */

#ifndef XOS_UI_VIEW_MODEL_DRAG_DROP_H
#define XOS_UI_VIEW_MODEL_DRAG_DROP_H

#include "command-history.h"
#include "data-model.h"
#include "include/core/SkPoint.h"

#include <any>

namespace XOS::UI {

class Element;
class Window;

/**
 * @brief In-process transfer group. Native handoff sends no application data out of the process.
 */
class DragDrop final : public std::enable_shared_from_this<DragDrop> {
public:

    struct Row;

    /**
     * @brief Registered recipient and callbacks for evaluating and accepting a drop.
     */
    struct Target {
        /**
         * @brief Predicate deciding whether to accept a proposed transfer.
         */
        std::function<bool(const std::any&, SkPoint)> accept_;

        /**
         * @brief Temporary feedback shown before committing a change.
         */
        std::function<void(std::optional<SkPoint>)> preview_;

        /**
         * @brief Callback committing a transfer at the final pointer position.
         */
        std::function<bool(const std::any&, SkPoint)> drop_;
    };

    /**
     * @brief Initialize the drag drop with the supplied history.
     * @param history Command history for undo and redo.
     */
    explicit DragDrop(std::shared_ptr<CommandHistory> history = {}) : history_(std::move(history)) {
    }

    /**
     * @brief Prevent copying of the drag drop instance.
     */
    DragDrop(const DragDrop&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    DragDrop& operator=(const DragDrop&) = delete;

    /**
     * @brief Read the history.
     * @return Shared command history, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<CommandHistory> GetHistory() const noexcept {
        return history_;
    }

    /**
     * @brief Associate a new entry with its owner.
     * @param target Destination of the operation.
     * @param callbacks Callbacks.
     * @return A token that keeps the subscription active until released.
     */
    [[nodiscard]] Observation Register(Element& target, Target callbacks);

    /**
     * @brief Begin after crossing the gesture threshold. Points are local to the captured source.
     * @param source Originating element.
     * @param point Position to test in the target coordinate space.
     * @param payload Payload.
     * @return True if the operation succeeds.
     */
    bool Begin(Element& source, SkPoint point, std::any payload);

    /**
     * @brief Track the current drop target under the pointer.
     * @param point Position to test in the target coordinate space.
     * @return True if the operation succeeds.
     */
    bool Update(SkPoint point);

    /**
     * @brief Offer the payload to the target at the release position.
     * @param point Position to test in the target coordinate space.
     * @return True if the operation succeeds.
     */
    bool Drop(SkPoint point);

    /**
     * @brief Check whether the drag drop can cel.
     * @return True when the drag drop can cel.
     */
    bool Cancel();

    /**
     * @brief Check whether the drag drop is active.
     * @return True when the drag drop is active.
     */
    [[nodiscard]] bool IsActive() const noexcept {
        return static_cast<bool>(session_);
    }

    /**
     * @brief Check whether the drag drop is native.
     * @return True when the drag drop is native.
     */
    [[nodiscard]] bool IsNative() const noexcept;

    /**
     * @brief Check whether the drag drop is source.
     * @param source Originating element.
     * @return True when the drag drop is source.
     */
    [[nodiscard]] bool IsSource(const Element& source) const noexcept;

private:

    struct Receiver;
    struct Session;

    /**
     * @brief Route the drag event through the element tree.
     * @param point Position to test in the target coordinate space.
     * @param release Release.
     * @return True if the operation succeeds.
     */
    bool Route(SkPoint point, bool release);

    /**
     * @brief Dispatch a drag event to the chosen target.
     * @param window Native window associated with the operation.
     * @param point Position to test in the target coordinate space.
     * @param release Release.
     * @return True if the operation succeeds.
     */
    bool Deliver(std::shared_ptr<Window> window, SkPoint point, bool release);

    /**
     * @brief Remove transient drop feedback from the current target.
     * @param session Session.
     * @return True if the operation succeeds.
     */
    bool ClearPreview(const std::shared_ptr<Session>& session);

    /**
     * @brief Active receivers eligible for hit testing.
     */
    std::vector<std::weak_ptr<Receiver>> targets_;

    /**
     * @brief Shared session retained while the drag drop needs it.
     */
    std::shared_ptr<Session> session_;

    /**
     * @brief Shared history retained while the drag drop needs it.
     */
    std::shared_ptr<CommandHistory> history_;
};

}

#include "drag-row.h"

#endif  // XOS_UI_VIEW_MODEL_DRAG_DROP_H
