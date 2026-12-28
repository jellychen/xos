#pragma once

#include "observation.h"

#include <deque>
#include <string>
#include <string_view>

namespace XOS::UI {

/** Bounded undo/redo history. An operation returning false must leave its state unchanged. */
class CommandHistory final : public std::enable_shared_from_this<CommandHistory> {
public:

    using Operation = std::function<bool()>;

    explicit CommandHistory(std::size_t limit = 100) : limit_(limit) {
    }

    CommandHistory(const CommandHistory&)            = delete;
    CommandHistory& operator=(const CommandHistory&) = delete;

    bool Execute(std::string label, Operation apply, Operation revert);
    bool Undo();
    bool Redo();
    bool Clear();

    [[nodiscard]] bool CanUndo() const noexcept {
        return cursor_ > 0;
    }

    [[nodiscard]] bool CanRedo() const noexcept {
        return cursor_ < entries_.size();
    }

    [[nodiscard]] std::string_view UndoLabel() const noexcept;
    [[nodiscard]] std::string_view RedoLabel() const noexcept;

    [[nodiscard]] Observation Observe(std::function<void()> changed) {
        return changes_.Add(std::move(changed));
    }

private:

    struct Edit {
        std::string label_;
        Operation   apply_, revert_;
    };

    const std::size_t   limit_;
    std::deque<Edit>    entries_;
    std::size_t         cursor_ = 0;
    bool                busy_   = false;
    Detail::Observers<> changes_;
};

}
