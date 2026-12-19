/**
 * @file history.h
 * @brief Caller-owned, bounded checkpoints for one editable surface.
 */

#ifndef TS_SURFACE_HISTORY_H
#define TS_SURFACE_HISTORY_H

#include "base/containers/noncopyable.h"
#include "mesh.h"

#include <cstdint>
#include <deque>
#include <limits>
#include <memory>

namespace XOS::TS::Surface {

/**
 * @brief Retains explicit COW versions in insertion order for one mesh.
 * @details Rollback keeps newer versions available. Only MakeSnapshot, SetMaxSnapshots
 * and Clear change the retained set. Serialize calls with edits to the live mesh.
 */
class History final : public Base::Noncopyable {
public:

    using SnapshotId = std::uint64_t;

    /**
     * @brief Associates the history with an existing mesh without recording a version.
     * @param mesh Live mesh whose object identity is preserved across restores.
     * @param maxSnapshots Maximum retained checkpoints. Zero disables recording.
     * @throws std::invalid_argument When the mesh is null.
     */
    explicit History(
        std::shared_ptr<Mesh> mesh,
        size_t                maxSnapshots = std::numeric_limits<size_t>::max());

    /**
     * @brief Saves the current mesh and evicts the oldest checkpoint if the limit is exceeded.
     * @return Non-owning identifier, or zero when recording is disabled.
     * @throws std::overflow_error If no further unique identifiers are available.
     */
    [[nodiscard]] SnapshotId MakeSnapshot();

    /**
     * @brief Restores a saved version without consuming it or recording the current edit.
     * @param id Identifier returned by this history.
     * @return False without modifying the mesh for foreign, zero or evicted identifiers.
     * @details Reacquire borrowed properties, access tables and editing contexts after success.
     */
    [[nodiscard]] bool Rollback(SnapshotId id);

    /**
     * @brief Restores the newest retained version.
     * @return False when the history is empty.
     */
    [[nodiscard]] bool Rollback();

    /**
     * @brief Changes the checkpoint bound and immediately releases excess oldest entries.
     * @param count Maximum number of retained checkpoints. Zero also clears existing entries.
     */
    void SetMaxSnapshots(size_t count) noexcept;

    /**
     * @brief Returns the configured history bound.
     * @return Maximum number of retained checkpoints.
     */
    [[nodiscard]] size_t MaxSnapshots() const noexcept {
        return limit_;
    }

    /**
     * @brief Reports retained checkpoints without counting the live mesh.
     * @return Number of available rollback targets.
     */
    [[nodiscard]] size_t SnapshotCount() const noexcept {
        return saved_.size();
    }

    /**
     * @brief Drops every checkpoint without changing the live mesh or its configured bound.
     */
    void Clear() noexcept {
        saved_.clear();
    }

private:

    /**
     * @brief A non-recycled key and the only history-owned reference to its saved mesh.
     */
    struct Entry {
        SnapshotId                  id_;
        std::shared_ptr<const Mesh> mesh_;
    };

    /**
     * @brief The editor's live object, independent of the retained checkpoints.
     */
    std::shared_ptr<Mesh> mesh_;

    /**
     * @brief Oldest version first. Restoring an entry never changes eviction order.
     */
    std::deque<Entry> saved_;

    /**
     * @brief Bound on the number of retained entries, including newer rollback targets.
     */
    size_t limit_;
};

}

#endif
