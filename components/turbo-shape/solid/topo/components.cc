/**
 * @file components.cc
 * @brief Compacts and verifies independent planar shell components.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "components.h"

#include <algorithm>
#include <limits>
#include <numeric>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Separates disconnected components and validates each compacted shell.
 * @param points Shared original and section vertices.
 * @param faces Consumed candidate faces.
 * @param output Independently owned shells, discarded together on failure.
 * @param maps Optional source indices, one map per output shell.
 * @return True only for a nonempty family of closed solids.
 */
bool BuildComponents(
    std::span<const glm::dvec3> points,
    std::vector<PlanarFace>&    faces,
    std::vector<Body>&          output,
    std::vector<ComponentMap>*  maps) {
    if (maps && (!maps->empty() || !output.empty())) {
        return false;
    }
    using Index          = std::uint32_t;
    using Point          = glm::dvec3;
    using Faces          = std::vector<PlanarFace>;
    constexpr auto kNone = std::numeric_limits<Index>::max();

    /*
     * Join faces at every common vertex. A vertex-only contact therefore
     * reaches the fan check together and cannot escape as two valid shells.
     */
    std::vector<Index> parent(faces.size()), owner(points.size(), kNone);
    std::iota(parent.begin(), parent.end(), 0u);
    const auto root = [&](Index i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i         = parent[i];
        }
        return i;
    };
    for (Index i = 0; i < faces.size(); ++i) {
        const auto& face = faces[i];
        for (std::size_t j = 0; j <= face.holes_.size(); ++j) {
            for (auto v : j ? face.holes_[j - 1] : face.outer_) {
                if (owner[v] == kNone) {
                    owner[v] = i;
                } else {
                    parent[root(i)] = root(owner[v]);
                }
            }
        }
    }

    /*
     * A vertex can occur in one component only. Reuse its owner slot for the
     * compact index without resetting a shell-sized array per component.
     */
    std::vector<Index> group(faces.size(), kNone);
    std::vector<Faces> batches;
    for (Index i = 0; i < faces.size(); ++i) {
        auto& slot = group[root(i)];
        if (slot == kNone) {
            slot = Index(batches.size());
            batches.emplace_back();
            if (maps) {
                maps->emplace_back();
            }
        }
        if (maps) {
            (*maps)[slot].faces_.push_back(i);
        }
        batches[slot].push_back(std::move(faces[i]));
    }
    std::ranges::fill(owner, kNone);
    std::vector<Point> local;
    output.reserve(batches.size());
    for (std::size_t slot = 0; slot < batches.size(); ++slot) {
        auto& batch = batches[slot];
        local.clear();
        for (auto& face : batch) {
            for (std::size_t i = 0; i <= face.holes_.size(); ++i) {
                for (auto& v : i ? face.holes_[i - 1] : face.outer_) {
                    if (owner[v] == kNone) {
                        owner[v] = Index(local.size());
                        local.push_back(points[v]);
                        if (maps) {
                            (*maps)[slot].vertices_.push_back(v);
                        }
                    }
                    v = owner[v];
                }
            }
        }
        if (!output.emplace_back(Body::FromFaces(local, batch))) {
            return false;
        }
    }
    return !output.empty();
}

}
