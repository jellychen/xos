/** @file rig-islands.h
 * @brief Recover a disconnected skin when a closed shell receives no heat seeds.
 */
#pragma once
#include "rig/session.h"
#include "soup/soup.h"
#include "world-geometry.h"
#include <numeric>

namespace XOS::Sr3d::Detail {
struct RigIsland {
    std::vector<uint32_t> vertices_;
    Cage                  mesh_;
};

// Components are defined by shared vertex indices, never by distance. A belt
// and the body underneath it must not exchange influences through a weld.
inline std::vector<RigIsland> RigIslands(const Cage& mesh) {
    std::vector<uint32_t> root(mesh.points_.size()), local(root.size());
    std::iota(root.begin(), root.end(), 0);
    auto find = [&](uint32_t i) {
        while (root[i] != i) {
            root[i] = root[root[i]];
            i       = root[i];
        }
        return i;
    };
    for (size_t f = 0; f + 1 < mesh.offsets_.size(); ++f) {
        auto ring = mesh.Face(f);
        for (auto i : ring) {
            root[find(i)] = find(ring.front());
        }
    }
    std::vector<uint32_t>  index(root.size(), UINT32_MAX);
    std::vector<RigIsland> result;
    for (uint32_t i = 0; i < root.size(); ++i) {
        auto& id = index[find(i)];
        if (id == UINT32_MAX) {
            id = uint32_t(result.size());
            result.emplace_back();
        }
        auto& a  = result[id];
        local[i] = uint32_t(a.vertices_.size());
        a.vertices_.push_back(i);
        a.mesh_.points_.push_back(mesh.points_[i]);
    }
    for (size_t f = 0; f + 1 < mesh.offsets_.size(); ++f) {
        auto  ring = mesh.Face(f);
        auto& sub  = result[index[find(ring.front())]].mesh_;
        for (auto i : ring) {
            sub.corners_.push_back(local[i]);
        }
        sub.offsets_.push_back(uint32_t(sub.corners_.size()));
    }
    return result;
}

// Called only after the complete rest mesh passes the native safety check.
// Keep the heat solve on every seeded component. A separate, unseeded shell
// (eye, button, badge) follows the closest segment as one rigid piece.
inline TS::Rig::Result BindIslands(
    const Cage&                    mesh,
    std::span<const TS::Rig::Bone> bones,
    std::vector<TS::Rig::Weights>& rows,
    int&                           rigid,
    const TS::Rig::Session*        current   = nullptr,
    std::span<const uint32_t>      selection = {}) {
    namespace R  = TS::Rig;
    auto islands = RigIslands(mesh);
    if (islands.size() < 2) {
        return {R::Status::INVALID_WEIGHTS};
    }
    rows.resize(mesh.points_.size());
    std::vector<bool> edit(rows.size(), selection.empty());
    for (auto i : selection) {
        edit[i] = true;
    }
    if (current) {
        for (uint32_t i = 0; i < rows.size(); ++i) {
            auto w = current->GetWeights(i);
            rows[i].assign(w.begin(), w.end());
        }
    }
    for (const auto& island : islands) {
        const auto& ids = island.vertices_;
        if (std::ranges::none_of(ids, [&](auto i) { return edit[i]; })) {
            continue;
        }
        R::Session              part;
        std::vector<R::Weights> initial;
        if (current) {
            initial.reserve(ids.size());
            for (auto i : ids) {
                initial.push_back(rows[i]);
            }
        }
        auto status = part.Bind(SoupFrom(island.mesh_), bones, initial);
        if (current && status) {
            for (uint32_t i = 0; i < bones.size(); ++i) {
                if (current->IsLocked(i)) {
                    auto lock = part.Lock(i, true);
                    if (!lock) {
                        return lock;
                    }
                }
            }
            status = part.RefreshWeights();
        }
        if (status) {
            for (uint32_t j = 0; j < ids.size(); ++j) {
                if (edit[ids[j]]) {
                    auto w = part.GetWeights(j);
                    rows[ids[j]].assign(w.begin(), w.end());
                }
            }
            continue;
        }
        if (status.status_ != R::Status::INVALID_WEIGHTS) {
            return status;
        }
        glm::dvec3 p(0.);
        for (auto i : ids) {
            p += glm::dvec3(mesh.points_[i]);
        }
        p /= double(ids.size());
        double best    = std::numeric_limits<double>::infinity();
        auto   nearest = R::kNoBone;
        for (uint32_t i = 0; i < bones.size(); ++i) {
            if (current && current->IsLocked(i)) {
                continue;
            }
            const auto& b     = bones[i];
            const auto  a     = b.tail_ - b.head_;
            const auto  delta = p - b.head_;
            const auto  d =
                glm::length(delta - a * std::clamp(glm::dot(delta, a) / glm::dot(a, a), 0., 1.));
            if (d < best) {
                best    = d;
                nearest = i;
            }
        }
        if (nearest == R::kNoBone) {
            return {R::Status::LOCKED};
        }
        ++rigid;
        for (auto i : ids) {
            if (edit[i]) {
                auto& row = rows[i];
                std::erase_if(row, [&](auto w) { return !current || !current->IsLocked(w.bone_); });
                double available = 1;
                for (auto w : row) {
                    available -= w.weight_;
                }
                if (available > 1.e-12) {
                    row.push_back({nearest, available});
                }
                std::ranges::sort(row, {}, &R::Influence::bone_);
            }
        }
    }
    return {};
}
}
