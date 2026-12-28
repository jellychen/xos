/**
 * @file playback.cc
 * @brief Caches only validated meshes for a fixed rest binding, pose tracks and IK settings.
 */

#include "playback.h"

namespace XOS::TS::Rig::Detail {

/**
 * @brief Starts an empty cache with a caller-selected budget.
 * @param bytes Maximum charged bytes.
 */
Playback::Playback(size_t bytes) : budget_(bytes) {
}

/**
 * @brief Looks up an exact sample and refreshes its eviction order.
 * @param frame Finite requested time, including subframes.
 * @return Validated preview or an empty pointer.
 */
std::shared_ptr<const Soup> Playback::Find(double frame) {
    const auto it = index_.find(frame);
    if (it == index_.end()) {
        return {};
    }
    entries_.splice(entries_.begin(), entries_, it->second);
    return it->second->mesh_;
}

/**
 * @brief Charges every packed stream, even if two entries share the same result.
 * @param frame Previously absent sample time.
 * @param mesh Fully inspected preview of this action.
 */
void Playback::Remember(double frame, const std::shared_ptr<const Soup>& mesh) {
    const size_t bytes =
        sizeof(Soup) + sizeof(Entry) + sizeof(decltype(index_)::value_type) +
        mesh->Vertices().View().size_bytes() + mesh->VerticesNormal().View().size_bytes() +
        mesh->VerticesColor().View().size_bytes() + mesh->VerticesUv().View().size_bytes() +
        mesh->FacesNormal().View().size_bytes() + mesh->FacesIndices().View().size_bytes() +
        mesh->FacesVerticesStart().View().size_bytes() +
        mesh->FacesVerticesCount().View().size_bytes() +
        mesh->FacesVerticesUv().View().size_bytes() + mesh->LooseEdgesIndices().View().size_bytes();
    if (bytes > budget_) {
        return;
    }

    /*
     * Stage the list node before allocating its index. A failed allocation
     * leaves the existing cache intact. Splicing preserves the iterator.
     */
    std::list<Entry> staged;
    staged.push_front({frame, bytes, mesh});
    if (!index_.emplace(frame, staged.begin()).second) {
        return;
    }
    while (used_ > budget_ - bytes) {
        const auto& last = entries_.back();
        index_.erase(last.frame_);
        used_ -= last.bytes_;
        entries_.pop_back();
    }
    entries_.splice(entries_.begin(), staged);
    used_ += bytes;
}

/**
 * @brief Releases all mesh references while retaining the budget.
 */
void Playback::Clear() noexcept {
    index_.clear();
    entries_.clear();
    used_ = 0;
}

/**
 * @brief Reports the current charge.
 * @return Estimated retained bytes excluding allocator overhead.
 */
size_t Playback::Bytes() const noexcept {
    return used_;
}

}
