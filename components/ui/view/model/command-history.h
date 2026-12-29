/**
 * @file command-history.h
 * @brief Manage grouped undo and redo operations on the UI thread.
 */

#ifndef XOS_UI_VIEW_MODEL_COMMAND_HISTORY_H
#define XOS_UI_VIEW_MODEL_COMMAND_HISTORY_H

#include "observation.h"

#include <deque>
#include <string>
#include <string_view>

namespace XOS::UI {

/**
 * @brief Bounded undo/redo history. An operation returning false must leave its state unchanged.
 */
class CommandHistory final : public std::enable_shared_from_this<CommandHistory> {
public:

    using Operation = std::function<bool()>;

    /**
     * @brief Initialize the command history with the supplied limit.
     * @param limit Limit.
     */
    explicit CommandHistory(std::size_t limit = 100) : limit_(limit) {
    }

    /**
     * @brief Prevent copying of the command history instance.
     */
    CommandHistory(const CommandHistory&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    CommandHistory& operator=(const CommandHistory&) = delete;

    /**
     * @brief Apply an action and record its inverse for undo.
     * @param label Label.
     * @param apply Apply.
     * @param revert Revert.
     * @return True if the operation succeeds.
     */
    bool Execute(std::string label, Operation apply, Operation revert);

    /**
     * @brief Restore the state preceding the latest committed edit.
     * @return True if the operation succeeds.
     */
    bool Undo();

    /**
     * @brief Reapply the next edit on the redo stack.
     * @return True if the operation succeeds.
     */
    bool Redo();

    /**
     * @brief Discard both undo and redo entries.
     * @return True if the operation succeeds.
     */
    bool Clear();

    /**
     * @brief Check whether there is a committed edit to revert.
     * @return True when there is a committed edit to revert.
     */
    [[nodiscard]] bool CanUndo() const noexcept {
        return cursor_ > 0;
    }

    /**
     * @brief Check whether a reverted edit can be replayed.
     * @return True when a reverted edit can be replayed.
     */
    [[nodiscard]] bool CanRedo() const noexcept {
        return cursor_ < entries_.size();
    }

    /**
     * @brief Read the action label displayed for the next undo operation.
     * @return A borrowed view of the undo label.
     */
    [[nodiscard]] std::string_view UndoLabel() const noexcept;

    /**
     * @brief Read the action label displayed for the next redo operation.
     * @return A borrowed view of the redo label.
     */
    [[nodiscard]] std::string_view RedoLabel() const noexcept;

    /**
     * @brief Register a callback until the returned observation is released.
     * @param changed Whether the previous state changed.
     * @return A token that keeps the subscription active until released.
     */
    [[nodiscard]] Observation Observe(std::function<void()> changed) {
        return changes_.Add(std::move(changed));
    }

private:

    /**
     * @brief Paired redo and undo operations stored as a single history entry.
     */
    struct Edit {
        /**
         * @brief Human-readable action name used in history menus.
         */
        std::string label_;

        /**
         * @brief Callback that performs or repeats the edit.
         */
        Operation apply_;

        /**
         * @brief Callback that restores the state before the edit.
         */
        Operation revert_;
    };

    /**
     * @brief Maximum number of undo entries retained.
     */
    const std::size_t limit_;

    /**
     * @brief Retained commands in execution order.
     */
    std::deque<Edit> entries_;

    /**
     * @brief Boundary between applied entries and entries available for redo.
     */
    std::size_t cursor_ = 0;

    /**
     * @brief Prevents nested history mutations during apply and undo.
     */
    bool busy_ = false;

    /**
     * @brief Changes used by the command history.
     */
    Detail::Observers<> changes_;
};

}

#endif  // XOS_UI_VIEW_MODEL_COMMAND_HISTORY_H
