#include "command.h"

#include "common/functional/scope-exit.h"

#include <utility>

namespace XOS::UI {

Command::Command(std::string title, std::function<void()> execute)
    : title_(std::move(title)), execute_(std::move(execute)) {
}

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

void Command::Notify() {
    const auto keep = weak_from_this().lock();
    changed_.Notify();
}

void Command::SetEnabled(bool enabled) {
    if (changed_.IsNotifying()) {
        return;
    }
    if (std::exchange(enabled_, enabled) != enabled) {
        Notify();
    }
}

void Command::SetChecked(bool checked) {
    if (changed_.IsNotifying()) {
        return;
    }
    if (std::exchange(checked_, checked) != checked) {
        Notify();
    }
}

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

std::string Shortcut::Label() const {
#if defined(__APPLE__)
    std::string label = shift_ ? "⇧⌘" : "⌘";
#else
    std::string label = shift_ ? "Ctrl+Shift+" : "Ctrl+";
#endif
    label += letter_ >= 'a' && letter_ <= 'z' ? static_cast<char>(letter_ - 'a' + 'A') : letter_;
    return label;
}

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
