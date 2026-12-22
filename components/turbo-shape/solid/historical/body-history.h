/**
 * @file body-history.h
 * @brief Provides bounded undo and redo for solid snapshots.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_HISTORICAL_BODY_HISTORY_H
#define TS_SOLID_HISTORICAL_BODY_HISTORY_H

#include "solid/split/split-record.h"
#include "solid/split/split-tool.h"

#include <deque>
#include <memory>

namespace XOS::TS::Solid {

/**
 * @brief Single-editor timeline retaining immutable snapshots without copying their geometry.
 * @details Keep Current() by value across edits. Mutations on the timeline require serialization.
 */
class BodyHistory {
public:

    /**
     * @brief Creates an empty timeline with a fixed retention bound.
     * @param capacity Number of snapshots to retain, including the current one. Zero keeps one.
     */
    explicit BodyHistory(std::size_t capacity = 64) : capacity_(capacity ? capacity : 1) {
    }

    /**
     * @brief Publishes a completed edit and discards obsolete redo entries.
     * @param body Candidate snapshot. Empty and unchanged snapshots do not change history.
     * @return True if a new revision was added.
     */
    [[nodiscard]] bool Commit(const Body& body);

    /**
     * @brief Commits a face imprint with its original face and edge ancestry.
     * @param faces Unique face ids in the active snapshot.
     * @param tool Planar support or straight open sweep fields.
     * @param allowMisses Keep untouched faces when at least one face was split.
     * @return Retained operation record or no pointer on failure. A failed edit preserves redo.
     */
    [[nodiscard]] std::shared_ptr<const SplitRecord> CommitSplit(
        std::span<const std::size_t> faces,
        const SplitTool&             tool,
        bool                         allowMisses = false);

    /**
     * @brief Retains the ancestry belonging to the current revision.
     * @return Shared immutable split record or null for ordinary commits and empty timelines.
     */
    [[nodiscard]] std::shared_ptr<const SplitRecord> CurrentSplit() const noexcept {
        return entries_.empty() ? nullptr : entries_[cursor_].second;
    }

    /**
     * @brief Returns the active snapshot with independent ownership.
     * @return Shared immutable body or an empty handle before the first commit.
     */
    [[nodiscard]] Body Current() const noexcept {
        return entries_.empty() ? Body{} : entries_[cursor_].first;
    }

    /**
     * @brief Steps back by one committed edit.
     * @return False at the start of the retained timeline.
     */
    [[nodiscard]] bool Undo() noexcept;

    /**
     * @brief Restores the next revision in the current branch.
     * @return False when no redo revision remains.
     */
    [[nodiscard]] bool Redo() noexcept;

    /**
     * @brief Releases all revisions without invalidating snapshots owned by callers.
     */
    void Clear() noexcept;

private:

    /**
     * @brief Chronological snapshots, retention limit and index of the current revision.
     */
    std::deque<std::pair<Body, std::shared_ptr<const SplitRecord>>> entries_;
    std::size_t                                                     capacity_;
    std::size_t                                                     cursor_ = 0;
};

}

#endif
