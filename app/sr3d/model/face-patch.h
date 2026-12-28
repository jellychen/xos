/**
 * @file face-patch.h
 * @brief Copy a selected set of control polygons into an independent local mesh.
 */
#ifndef APP_SR3D_MODEL_FACE_PATCH_H
#define APP_SR3D_MODEL_FACE_PATCH_H

#include "topology.h"
#include <unordered_map>

namespace XOS::Sr3d::Detail {

/**
 * @brief Preserve winding and shared vertices without welding coincident seams.
 * @param source Immutable mesh in the object's coordinate frame.
 * @param faces Sorted, unique face selection.
 * @param stop Cancellation from the owning window.
 * @return Compact copy or null if a selection or polygon is invalid.
 */
[[nodiscard]] inline std::shared_ptr<const Cage> CopyFacePatch(
    const Cage& source, const PartIds& faces, std::stop_token stop = {}) {
    if (faces.empty() || source.offsets_.empty() || stop.stop_requested()) {
        return {};
    }
    auto patch = std::make_shared<Cage>();
    std::unordered_map<std::uint32_t, std::uint32_t> remap;
    patch->offsets_.reserve(faces.size() + 1);
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const auto id = faces[i];
        if (id >= source.offsets_.size() - 1 || (i && id <= faces[i - 1]) ||
            stop.stop_requested()) {
            return {};
        }
        const auto first = source.offsets_[id];
        const auto last  = source.offsets_[id + 1];
        if (last > source.corners_.size() || last <= first || last - first < 3) {
            return {};
        }
        for (auto vertex : source.Face(id)) {
            if (vertex >= source.points_.size()) {
                return {};
            }
            const auto [it, added] = remap.try_emplace(vertex, patch->points_.size());
            if (added) {
                patch->points_.push_back(source.points_[vertex]);
            }
            patch->corners_.push_back(it->second);
        }
        patch->offsets_.push_back(static_cast<std::uint32_t>(patch->corners_.size()));
    }
    return patch;
}

}
#endif
