/**
 * @file body-history.cc
 * @brief Manages a single editable history of validated body snapshots.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body-history.h"

namespace XOS::TS::Solid {

/**
 * @brief Commits a validated snapshot without destroying redo data on failed edits.
 * @param body New immutable revision.
 * @return True when the active revision changes.
 */
bool BodyHistory::Commit(const Body& body) {
    if (!body || (!entries_.empty() && &entries_[cursor_].Shell() == &body.Shell())) {
        return false;
    }
    if (cursor_ + 1 < entries_.size()) {
        entries_[cursor_ + 1] = body;
        entries_.resize(cursor_ + 2);
    } else {
        entries_.push_back(body);
    }
    if (entries_.size() > capacity_) {
        entries_.pop_front();
    }
    cursor_ = entries_.size() - 1;
    return true;
}

/**
 * @brief Selects the previous retained snapshot.
 * @return True if the cursor moved.
 */
bool BodyHistory::Undo() noexcept {
    if (!cursor_) {
        return false;
    }
    --cursor_;
    return true;
}

/**
 * @brief Advances to the next snapshot when the branch is still live.
 * @return True if the cursor moved.
 */
bool BodyHistory::Redo() noexcept {
    if (cursor_ + 1 >= entries_.size()) {
        return false;
    }
    ++cursor_;
    return true;
}

/**
 * @brief Drops only references held by the editing timeline.
 */
void BodyHistory::Clear() noexcept {
    entries_.clear();
    cursor_ = 0;
}

}
