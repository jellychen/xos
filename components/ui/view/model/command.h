/**
 * @file command.h
 * @brief Coordinate the enabled state, checked state and invocation of a shared action.
 */

#ifndef XOS_UI_VIEW_MODEL_COMMAND_H
#define XOS_UI_VIEW_MODEL_COMMAND_H

#include "observation.h"
#include "../../backend/key-event.h"

#include <string>
#include <string_view>

namespace XOS::UI {

/**
 * @brief One action shared by buttons, menus and key bindings.
 */
class Command final : public std::enable_shared_from_this<Command> {
public:

    /**
     * @brief Initialize the command.
     * @param title User-visible title.
     * @param execute Execute.
     */
    Command(std::string title, std::function<void()> execute);

    /**
     * @brief Prevent copying of the command instance.
     */
    Command(const Command&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    Command& operator=(const Command&) = delete;

    /**
     * @brief Run the registered action if the command is enabled.
     * @return True if the operation succeeds.
     */
    bool Invoke();

    /**
     * @brief Update the enabled.
     * @param enabled Enabled to apply.
     */
    void SetEnabled(bool enabled);

    /**
     * @brief Update the checked.
     * @param checked Checked for checked.
     */
    void SetChecked(bool checked);

    /**
     * @brief Update the title.
     * @param title User-visible title.
     */
    void SetTitle(std::string_view title);

    /**
     * @brief Check whether the command is enabled.
     * @return True when the command is enabled.
     */
    [[nodiscard]] bool IsEnabled() const noexcept {
        return enabled_ && static_cast<bool>(execute_);
    }

    /**
     * @brief Check whether the command is checked.
     * @return True when the command is checked.
     */
    [[nodiscard]] bool IsChecked() const noexcept {
        return checked_;
    }

    /**
     * @brief Read the title.
     * @return The current title.
     */
    [[nodiscard]] std::string_view GetTitle() const noexcept {
        return title_;
    }

    /**
     * @brief Register a callback until the returned observation is released.
     * @param handler Callback to register for the requested operation.
     * @return A token that keeps the subscription active until released.
     */
    [[nodiscard]] Observation Observe(std::function<void()> handler) {
        return changed_.Add(std::move(handler));
    }

private:

    /**
     * @brief Deliver a change to the current set of live observers.
     */
    void Notify();

    /**
     * @brief Display title presented to the user.
     */
    std::string title_;

    /**
     * @brief Action invoked after checking availability.
     */
    std::function<void()> execute_;

    /**
     * @brief Listeners observing availability and presentation changes.
     */
    Detail::Observers<> changed_;

    /**
     * @brief Whether invocation is currently allowed.
     */
    bool enabled_ = true;

    /**
     * @brief Checkmark state shared by every presentation of this command.
     */
    bool checked_ = false;

    /**
     * @brief Guards against synchronous reentry into the same command.
     */
    bool executing_ = false;
};

/**
 * @brief Layout-independent letters. The primary modifier is Command on macOS and Control
 * elsewhere.
 */
struct Shortcut {
    /**
     * @brief Key used in the command shortcut.
     */
    char letter_;

    /**
     * @brief Whether the shortcut additionally requires Shift.
     */
    bool shift_ = false;

    /**
     * @brief Compare the key and modifiers against the registered shortcut.
     * @param key Lookup key.
     * @return True when the input matches the shortcut.
     */
    [[nodiscard]] bool Matches(const KeyEvent& key) const noexcept;

    /**
     * @brief Format a shortcut for display next to its command.
     * @return Formatted keyboard shortcut.
     */
    [[nodiscard]] std::string Label() const;

    /**
     * @brief Compare the stored values for equality.
     * @return True when both values compare equal.
     */
    bool operator==(const Shortcut&) const noexcept = default;
};

}

#endif  // XOS_UI_VIEW_MODEL_COMMAND_H
