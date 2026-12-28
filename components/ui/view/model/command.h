#pragma once

#include "observation.h"
#include "backend/key-event.h"

#include <string>
#include <string_view>

namespace XOS::UI {

/** One action shared by buttons, menus and key bindings. */
class Command final : public std::enable_shared_from_this<Command> {
public:

    Command(std::string title, std::function<void()> execute);
    Command(const Command&)            = delete;
    Command& operator=(const Command&) = delete;

    bool Invoke();
    void SetEnabled(bool enabled);
    void SetChecked(bool checked);
    void SetTitle(std::string_view title);

    [[nodiscard]] bool IsEnabled() const noexcept {
        return enabled_ && static_cast<bool>(execute_);
    }

    [[nodiscard]] bool IsChecked() const noexcept {
        return checked_;
    }

    [[nodiscard]] std::string_view GetTitle() const noexcept {
        return title_;
    }

    [[nodiscard]] Observation Observe(std::function<void()> handler) {
        return changed_.Add(std::move(handler));
    }

private:

    void                  Notify();
    std::string           title_;
    std::function<void()> execute_;
    Detail::Observers<>   changed_;
    bool                  enabled_   = true;
    bool                  checked_   = false;
    bool                  executing_ = false;
};

/** Layout-independent letters. The primary modifier is Command on macOS and Control elsewhere. */
struct Shortcut {
    char               letter_;
    bool               shift_ = false;
    [[nodiscard]] bool Matches(const KeyEvent& key) const noexcept;
    [[nodiscard]] std::string Label() const;
    bool               operator==(const Shortcut&) const noexcept = default;
};

}
