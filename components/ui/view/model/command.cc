/**
 * @file command.cc
 * @brief Coordinate the enabled state, checked state and invocation of a shared action.
 */

#include "command.h"

#include "common/functional/scope-exit.h"

#include <utility>

namespace XOS::UI {

/**
 * @brief Initialize the command.
 * @param title User-visible title.
 * @param execute Execute.
 */
Command::Command(std::string title, std::function<void()> execute)
    : title_(std::move(title)), execute_(std::move(execute)) {
}

/**
 * @brief Run the registered action if the command is enabled.
 * @return True if the operation succeeds.
 */
bool Command::Invoke() {
    if (!IsEnabled() || executing_) {
        return false;
    }
    const auto keep = weak_from_this().lock();
    executing_      = true;
    const Common::ScopeExit done([&]() noexcept { executing_ = false; });
    execute_();
    return true;
}

/**
 * @brief Deliver a change to the current set of live observers.
 */
void Command::Notify() {
    const auto keep = weak_from_this().lock();
    changed_.Notify();
}

/**
 * @brief Update the enabled.
 * @param enabled Enabled to apply.
 */
void Command::SetEnabled(bool enabled) {
    if (changed_.IsNotifying()) {
        return;
    }
    if (std::exchange(enabled_, enabled) != enabled) {
        Notify();
    }
}

/**
 * @brief Update the checked.
 * @param checked Checked for checked.
 */
void Command::SetChecked(bool checked) {
    if (changed_.IsNotifying()) {
        return;
    }
    if (std::exchange(checked_, checked) != checked) {
        Notify();
    }
}

/**
 * @brief Update the title.
 * @param title User-visible title.
 */
void Command::SetTitle(std::string_view title) {
    if (changed_.IsNotifying()) {
        return;
    }
    if (title_ == title) {
        return;
    }
    title_ = title;
    Notify();
}

/**
 * @brief Format a shortcut for display next to its command.
 * @return Formatted keyboard shortcut.
 */
std::string Shortcut::Label() const {
#if defined(__APPLE__)
    std::string label = shift_ ? "⇧⌘" : "⌘";
#else
    std::string label = shift_ ? "Ctrl+Shift+" : "Ctrl+";
#endif
    label += letter_ >= 'a' && letter_ <= 'z' ? static_cast<char>(letter_ - 'a' + 'A') : letter_;
    return label;
}

/**
 * @brief Compare the key and modifiers against the registered shortcut.
 * @param key Lookup key.
 * @return True when the input matches the shortcut.
 */
bool Shortcut::Matches(const KeyEvent& key) const noexcept {
#if defined(__APPLE__)
    const bool primary = key.super_ && !key.control_;
#else
    const bool primary = key.control_ && !key.super_;
#endif
    if (!key.pressed_ || !primary || key.alt_ || key.shift_ != shift_) {
        return false;
    }
    const auto symbol = key.symbol_ >= 'A' && key.symbol_ <= 'Z' ? key.symbol_ + 32 : key.symbol_;
    const char letter =
        letter_ >= 'A' && letter_ <= 'Z' ? static_cast<char>(letter_ + 32) : letter_;
    return letter >= 'a' && letter <= 'z' && symbol == static_cast<unsigned>(letter);
}

}
