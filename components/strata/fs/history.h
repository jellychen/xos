/**
 * @file history.h
 * @brief Temporal path index and atomic subtree replacement.
 */

#ifndef STRATA_FS_HISTORY_H
#define STRATA_FS_HISTORY_H

#include "engine.h"

namespace XOS::Strata::Detail {

/**
 * @brief Validate a retained marker before presenting its label and description.
 * @param db Reader receiving malformed record errors.
 * @param row Snapshot marker from the ordered index.
 * @return Decoded snapshot, empty on error.
 */
Snapshot DecodeSnapshot(Database& db, const Row& row);

/**
 * @brief Resolve the latest revision no newer than the selected snapshot.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param version Upper revision bound, kMax for the live state.
 * @return Matching state or a zero-initialized record if absent.
 */
Version Find(Engine& engine, const std::string& path, Number version = kMax);

/**
 * @brief Resolve an existing path and reject missing or deleted states.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param version Upper revision bound, kMax for the live state.
 * @return Matching live state.
 */
Version Get(Engine& engine, const std::string& path, Number version = kMax);

/**
 * @brief Resolve one path only at a retained workspace boundary or exact legacy revision.
 * @param engine Locked volume.
 * @param path Canonical absolute path.
 * @param version Public read selector.
 * @return Selected entry with its view identifier, or an empty state on failure.
 */
Version SnapshotEntry(Engine& engine, const std::string& path, Number version);

/**
 * @brief Copy a verified range from an already resolved immutable regular file.
 * @param engine Locked workspace or exclusive offline reader.
 * @param name Canonical file path.
 * @param info Validated revision.
 * @param buffer Writable range of count bytes.
 * @param count Requested length in bytes.
 * @param offset Nonnegative starting position.
 * @return Bytes copied or minus one with a sticky storage error.
 */
Number CopyHistorical(
    Engine&            engine,
    const std::string& name,
    const Version&     info,
    void*              buffer,
    std::size_t        count,
    Number             offset);

/**
 * @brief Check that a required parent exists and is a directory.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 */
void Directory(Engine& engine, const std::string& path);

/**
 * @brief Enumerate a live or historical subtree in parent-first order.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param version Upper revision bound, kMax for the live state.
 * @return Owned list of absolute paths.
 */
std::vector<std::string> Tree(Engine& engine, const std::string& path, Number version = kMax);

/**
 * @brief Create a path revision and share its unchanged segment references before pruning.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param info Metadata of the referenced state.
 * @param from Source path for shared links, empty for the destination itself.
 * @param captured Unchanged live head captured under the writeback lock, or null to look it up.
 * @param changed Proven difference from the latest snapshot. For a private predecessor,
 * its existing marker must already contribute one to the change count.
 */
void Publish(
    Engine&            engine,
    const std::string& path,
    const Version&     info,
    const std::string& from     = {},
    const Version*     captured = nullptr,
    bool               changed  = false);

/**
 * @brief Advance every affected ancestor exactly once in this revision.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param includeRoot False when a later child will publish the root in this transaction.
 */
void Touch(Engine& engine, const std::string& path, bool includeRoot = true);

/**
 * @brief Publish a deletion or move and retarget descriptors on success.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param destination New name or empty to delete.
 */
void Replace(Engine& engine, const std::string& path, const std::string& destination);

/**
 * @brief Find the canonical parent of a non-root path, mapping root to itself.
 * @param path Absolute path within the volume.
 * @return Parent path including the leading slash.
 */
std::string Parent(const std::string& path);

/**
 * @brief Normalize absolute paths and reject parent traversal and embedded NULs.
 * @param db Receives validation errors.
 * @param path Absolute path within the volume.
 * @return Canonical, nonempty absolute path.
 */
std::string Clean(Database& db, const std::string& path);

/**
 * @brief Test the POSIX type bits of a retained state.
 * @param info Metadata of the referenced state.
 * @return True for a directory revision.
 */
bool IsDirectory(const Version& info);

/**
 * @brief Identify a replacement even if the final bytes or listing are unchanged.
 * @param left First binding at a canonical path.
 * @param right Second binding at that path.
 * @return True for distinct live bindings, ignoring projection and touch revisions.
 */
[[nodiscard]] inline bool Rebound(const Version& left, const Version& right) {
    return left.identity_ != right.identity_ && left.mode_ && right.mode_;
}

/**
 * @brief Validate the fixed inode fields and external key identifier.
 * @param db Database receiving a possible format error.
 * @param bytes Serialized inode.
 * @return Decoded revision or an empty state on error.
 */
Version DecodeVersion(Database& db, View bytes);

/**
 * @brief Remove all revisions for a detached file after its last descriptor closes.
 * @param engine Exclusive writer.
 * @param path Detached path.
 */
void RemoveVersions(Engine& engine, View path);

/**
 * @brief Clean up anonymous open descriptions left behind by a crashed process.
 * @param engine Exclusive writer during recovery.
 * @return True when cleanup touched the tree.
 */
bool RemoveDetached(Engine& engine);

/**
 * @brief Prune catalog entries without walking their changed paths or data blocks.
 * @param engine Exclusive writer with a loaded snapshot count.
 * @param keep Positive workspace snapshot limit.
 * @param protectedIds Optional pins calculated under the same uninterrupted lock.
 */
void PruneSnapshots(Engine& engine, Number keep, const std::set<Number>* protectedIds = nullptr);

/**
 * @brief Detect predecessor rows belonging to expired snapshots.
 * @param engine Locked volume.
 * @return True if collection has pending history work.
 */
bool HasExpired(Engine& engine);

/**
 * @brief Free predecessors owned solely by expired snapshots in the current transaction.
 * @param engine Exclusive writer.
 * @param limit Maximum number of changed paths to retire.
 */
void CollectExpired(Engine& engine, Number limit);

/**
 * @brief Erase all owned block references after ruling out live aliases.
 * @param engine Exclusive writer.
 * @param identity Birth revision of the selected file.
 */
void Redact(Engine& engine, Number identity);

/**
 * @brief Tombstone retained directory states without breaking snapshot pruning references.
 * @param engine Exclusive writer.
 * @param path Canonical name of the erased subtree.
 */
void RedactDirectories(Engine& engine, const std::string& path);
}

#endif
