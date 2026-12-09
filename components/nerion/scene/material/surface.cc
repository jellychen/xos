/**
 * @file surface.cc
 * @brief Publish edits to a MeshMaterial as an immutable scene recording input.
 */

#include "surface.h"

#include <limits>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Freeze current authored data and publish its next revision.
 */
void MeshMaterial::MarkNeedsUpdate() {
    if (publication_.version_ == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("Mesh material version is exhausted");
    }
    const auto next = publication_.version_ + 1;
    // The copy has a fresh publication record, so the old snapshot cannot be retained recursively.
    auto snapshot                   = std::make_shared<MeshMaterial>(*this);
    snapshot->publication_.version_ = next;
    publication_.snapshot_          = std::move(snapshot);
    publication_.version_           = next;
}

}  // namespace XOS::Nerion
