#include "command-history.h"
#include "common/functional/scope-exit.h"

namespace XOS::UI {

bool CommandHistory::Execute(std::string label, Operation apply, Operation revert) {
    if (busy_ || !apply || !revert || !limit_) {
        return false;
    }
    const auto keep = weak_from_this().lock();
    busy_ = true;
    const Common::ScopeExit finish([&]() noexcept { busy_ = false; });
    if (!apply()) {
        return false;
    }
    while (entries_.size() > cursor_) {
        entries_.pop_back();
    }
    entries_.push_back({std::move(label), std::move(apply), std::move(revert)});
    if (entries_.size() > limit_) {
        entries_.pop_front();
    }
    cursor_ = entries_.size();
    changes_.Notify();
    return true;
}

bool CommandHistory::Undo() {
    if (busy_ || !CanUndo()) {
        return false;
    }
    const auto keep = weak_from_this().lock();
    busy_ = true;
    const Common::ScopeExit finish([&]() noexcept { busy_ = false; });
    if (!entries_[cursor_ - 1].revert_()) {
        return false;
    }
    --cursor_;
    changes_.Notify();
    return true;
}

bool CommandHistory::Redo() {
    if (busy_ || !CanRedo()) {
        return false;
    }
    const auto keep = weak_from_this().lock();
    busy_ = true;
    const Common::ScopeExit finish([&]() noexcept { busy_ = false; });
    if (!entries_[cursor_].apply_()) {
        return false;
    }
    ++cursor_;
    changes_.Notify();
    return true;
}

bool CommandHistory::Clear() {
    if (busy_) {
        return false;
    }
    if (entries_.empty()) {
        return true;
    }
    const auto keep = weak_from_this().lock();
    busy_ = true;
    const Common::ScopeExit finish([&]() noexcept { busy_ = false; });
    entries_.clear();
    cursor_ = 0;
    changes_.Notify();
    return true;
}

std::string_view CommandHistory::UndoLabel() const noexcept {
    return CanUndo() ? std::string_view(entries_[cursor_ - 1].label_) : std::string_view{};
}

std::string_view CommandHistory::RedoLabel() const noexcept {
    return CanRedo() ? std::string_view(entries_[cursor_].label_) : std::string_view{};
}

}
