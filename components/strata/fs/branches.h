/**
 * @file branches.h
 * @brief Internal branch references and version ancestry under the volume lock.
 */

#ifndef STRATA_FS_BRANCHES_H
#define STRATA_FS_BRANCHES_H

#include "engine.h"

namespace XOS::Strata::Detail {

/**
 * @brief Validate name length and exclude controls and empty path components.
 * @param name Exact byte name.
 * @return True when the name has a unique nonempty representation.
 */
[[nodiscard]] bool BranchName(View name) noexcept;

/**
 * @brief Load the persistent selector, including a detached workspace.
 * @param engine Locked volume.
 * @return Selected name or an empty string when detached.
 */
[[nodiscard]] std::string ActiveBranch(Engine& engine);

/**
 * @brief Look up an exact branch without changing the selected workspace.
 * @param engine Locked volume.
 * @param name Validated branch name.
 * @param result Output including current selection.
 * @return True for an existing verified head. A miss sets ENOENT.
 */
[[nodiscard]] bool ReadBranch(Engine& engine, View name, Branch& result);

/**
 * @brief Check a new branch against live and retired names.
 * @param engine Locked volume.
 * @param name Candidate name.
 * @return True for a free, valid name.
 */
[[nodiscard]] bool VacantBranch(Engine& engine, View name);

/**
 * @brief Find the preferred maximal common ancestor of two version ids.
 * @param engine Locked volume.
 * @param left First ancestry node.
 * @param right Second ancestry node.
 * @param selected Optional output for the ancestry node, distinct from its readable version.
 * @return Common snapshot id, or zero if no retained ancestor is available.
 */
[[nodiscard]] Number
MergeBase(Engine& engine, Number left, Number right, Number* selected = nullptr);

/**
 * @brief Validate a version or publication node, including both backward edges.
 * @param child Positive graph id.
 * @param row Stored parent record.
 * @return True for a supported record with ordered ids and a valid layer hint.
 */
[[nodiscard]] bool ValidParents(Number child, const Row& row);

/**
 * @brief Read a publication owner after validating that the node maps to the visible tree.
 * @param engine Locked workspace.
 * @param branch Decoded branch reference.
 * @return Positive branch generation for a publication, zero for an ordinary head or on error.
 */
[[nodiscard]] Number Publisher(Engine& engine, const Branch& branch);

/**
 * @brief Require an exact ancestor and a readable tree before forking or publishing.
 * @param engine Locked workspace.
 * @param tip Observed reference node.
 * @param node Requested snapshot or publication node.
 * @return Readable snapshot, or zero with a sticky error.
 */
[[nodiscard]] Number RetainedAncestor(Engine& engine, Number tip, Number node);

/**
 * @brief Return branch heads and common ancestors needed by future merges.
 * @param engine Locked workspace performing retention.
 * @param keep Maximum number of distinct readable versions.
 * @return Protected ids, or an empty set with a sticky error when they cannot fit.
 */
[[nodiscard]] std::set<Number> BranchPins(Engine& engine, Number keep);

/**
 * @brief Pin the materialized version and its parents in the current transaction.
 * @param engine Locked writer.
 * @param label User-visible label.
 * @param message User-visible description.
 * @param second Second ancestry node or zero for an ordinary version.
 * @param first First ancestry node or zero for the selected version.
 */
void Capture(Engine& engine, View label, View message, Number second = 0, Number first = 0);

/**
 * @brief Move a branch and, only if selected, update its workspace selector.
 * @param engine Locked writer.
 * @param branch Source metadata of the reference being advanced.
 * @param head Committed or newly captured target id.
 * @param node Optional ancestry node if the head refers to a publication.
 */
void Advance(Engine& engine, const Branch& branch, Number head, Number node = 0);

/**
 * @brief Reject operations without history, inside batches or on a dirty checkout.
 * @param engine Locked volume after buffered I/O.
 * @param clean Require no local changes or open file descriptions.
 * @return True if the caller can proceed.
 */
[[nodiscard]] bool BranchReady(Engine& engine, bool clean = false);

/**
 * @brief Group branch mutations behind the bounded, content-checked LOG replay barrier.
 * @tparam Action Callable with all preconditions checked by the caller.
 * @param engine Locked volume with no open transaction.
 * @param action Metadata mutation. The first error cancels the entire change.
 * @return Zero on acceptance or minus one with a sticky storage error.
 */
template <typename Action>
int ChangeBranch(Engine& engine, const Action& action) {
    const auto& options = engine.options_;
    const bool  group   = options.workspace_ && options.writeback_bytes_ &&
                          options.metadata_backend_ == MetadataBackend::LOG &&
                          !options.unsafe_no_sync_ && !options.log_wal_ && options.spill_wal_bytes_;
    if (!engine.Begin(group ? options.spill_wal_bytes_ : 0)) {
        return -1;
    }
    if (group && !engine.db_.PendingWal()) {
        engine.buffered_.deadline_ = std::chrono::steady_clock::now() +
                                     std::chrono::milliseconds(options.writeback_interval_ms_);
    }
    engine.Mutate(action);
    engine.Finish(true, group);
    return engine.db_.error_ ? -1 : 0;
}

}

#endif
