/**
 * @file history.cc
 * @brief Stores and restores complete surface state without inspecting mesh elements.
 */

#include "history.h"

#include <algorithm>
#include <atomic>
#include <stdexcept>
#include <utility>

namespace XOS::TS::Surface {
namespace {

/**
 * @brief Allocates unique keys across independent histories without retaining their data.
 * @return The next positive checkpoint identifier.
 * @throws std::overflow_error Before a key could be reused.
 */
History::SnapshotId NextSnapshotId() {
    static std::atomic<History::SnapshotId> next{1};
    auto                                    id = next.load(std::memory_order_relaxed);
    do {
        if (!id) {
            throw std::overflow_error("Surface history identifier space exhausted");
        }
    } while (!next.compare_exchange_weak(id, id + 1, std::memory_order_relaxed));
    return id;
}

}

/**
 * @brief Retains the live mesh to keep it valid until the history is released.
 * @param mesh Active surface.
 * @param maxSnapshots Maximum number of checkpoints.
 * @throws std::invalid_argument If no surface was supplied.
 */
History::History(std::shared_ptr<Mesh> mesh, size_t maxSnapshots)
    : mesh_(std::move(mesh)), limit_(maxSnapshots) {
    if (!mesh_) {
        throw std::invalid_argument("Surface history requires a mesh");
    }
}

/**
 * @brief Publishes a checkpoint only after its COW descriptors have been copied.
 * @return Stable non-owning key, or zero while disabled.
 */
History::SnapshotId History::MakeSnapshot() {
    if (!limit_) {
        return 0;
    }
    const auto id = NextSnapshotId();
    saved_.push_back({id, mesh_->MakeSnapshot()});
    if (saved_.size() > limit_) {
        saved_.pop_front();
    }
    return id;
}

/**
 * @brief Restores the complete saved schema and page ownership in the active object.
 * @param id Key of the retained snapshot.
 * @return True if the key belongs to a retained version.
 */
bool History::Rollback(SnapshotId id) {
    const auto found =
        std::lower_bound(saved_.begin(), saved_.end(), id, [](const Entry& item, SnapshotId key) {
            return item.id_ < key;
        });
    if (found == saved_.end() || found->id_ != id) {
        return false;
    }
    *mesh_ = *found->mesh_;
    return true;
}

/**
 * @brief Restores the most recent explicit checkpoint.
 * @return True if a checkpoint was available.
 */
bool History::Rollback() {
    if (saved_.empty()) {
        return false;
    }
    *mesh_ = *saved_.back().mesh_;
    return true;
}

/**
 * @brief Enforces a smaller limit immediately without changing the editable version.
 * @param count New maximum, including zero to disable history.
 */
void History::SetMaxSnapshots(size_t count) noexcept {
    limit_ = count;
    while (saved_.size() > limit_) {
        saved_.pop_front();
    }
}

}
