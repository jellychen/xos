/**
 * @file body-history.cc
 * @brief Manages a single editable history of validated body snapshots.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body-history.h"

#include "solid/split/split.h"

namespace XOS::TS::Solid {

/**
 * @brief Commits a validated snapshot without destroying redo data on failed edits.
 * @param body New immutable revision.
 * @return True when the active revision changes.
 */
bool BodyHistory::Commit(const Body& body) {
    if (!body || (!entries_.empty() && &entries_[cursor_].first.Shell() == &body.Shell())) {
        return false;
    }
    if (cursor_ + 1 < entries_.size()) {
        entries_[cursor_ + 1] = {body, nullptr};
        entries_.resize(cursor_ + 2);
    } else {
        entries_.emplace_back(body, nullptr);
    }
    if (entries_.size() > capacity_) {
        entries_.pop_front();
    }
    cursor_ = entries_.size() - 1;
    return true;
}

/**
 * @brief Validates the entire candidate and allocates its record before changing the timeline.
 * @param faces Original selected face ids.
 * @param tool Oriented splitting tool.
 * @param allowMisses True to retain missed faces in the result.
 * @return Immutable provenance shared with the committed snapshot or null on failure.
 */
std::shared_ptr<const SplitRecord> BodyHistory::CommitSplit(
    std::span<const std::size_t> faces,
    const SplitTool&             tool,
    bool                         allowMisses) {
    const auto source = Current();
    if (!source) {
        return {};
    }
    auto result = allowMisses ? SplitFacesWhereCrossed(source, faces, tool)
                              : SplitAllFaces(source, faces, tool);
    if (!result) {
        return {};
    }
    auto record = std::make_shared<const SplitRecord>(std::move(*result));
    if (!Commit(record->result_.body_)) {
        return {};
    }
    entries_[cursor_].second = record;
    return record;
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
