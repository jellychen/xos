/**
 * @file part-transform.cc
 * @brief Map the Nerion control frame to distinct control vertices in local coordinates.
 */
#include "renderer.h"
#include "components/nerion/scene/object-transform.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/renderable/transformer.h"
#include <algorithm>
#include <glm/geometric.hpp>
#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/euler_angles.hpp>

namespace XOS::Sr3d::Detail {

/**
 * @brief Freeze the affected set, the selected bounds and the object transform.
 * @return Whether the captured vertices have a non-singular object frame.
 */
bool DashboardRenderer::PrepareParts() {
    const auto cage = CageFor(input_.active_);
    if (!cage) {
        return false;
    }
    const auto& entry = entries_[input_.active_];
    const auto  world = Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
    if (std::abs(glm::determinant(world)) < 1.e-12f) {
        return false;
    }
    auto ids = std::make_shared<std::vector<std::uint32_t>>();
    for (const auto id : input_.parts_) {
        if (input_.domain_ == 2) {
            if (id >= cage->offsets_.size() - 1) {
                return false;
            }
            const auto ring = cage->Face(id);
            ids->insert(ids->end(), ring.begin(), ring.end());
        } else {
            if (input_.domain_ == 1) {
                ids->push_back(id >> 32);
            }
            ids->push_back(static_cast<std::uint32_t>(id));
        }
    }
    std::sort(ids->begin(), ids->end());
    ids->erase(std::unique(ids->begin(), ids->end()), ids->end());
    if (ids->empty() || ids->back() >= cage->points_.size()) {
        return false;
    }
    const auto point = [&](auto id) { return glm::vec3(world * glm::vec4(cage->points_[id], 1)); };
    auto       low = point(ids->front()), high = low;
    for (auto id : *ids) {
        const auto p = point(id);
        low          = glm::min(low, p);
        high         = glm::max(high, p);
    }
    const auto center = (low + high) * .5f;
    part_pivot_       = std::make_shared<Nerion::Group>();
    part_pivot_->position_.Set(center.x, center.y, center.z);
    part_pivot_->rotation_ = entry.root_->rotation_;
    // Align the Z handle to one face normal and X to one edge tangent.
    if (input_.parts_.size() == 1 && input_.domain_) {
        auto      x = point(ids->back()) - point(ids->front());
        glm::vec3 z{0, 0, 1};
        if (input_.domain_ == 2) {
            const auto ring = cage->Face(input_.parts_.front());
            x               = point(ring[1]) - point(ring[0]);
            z               = glm::vec3(0);
            for (std::size_t i = 0; i < ring.size(); ++i) {
                z += glm::cross(
                    point(ring[i]) - center, point(ring[(i + 1) % ring.size()]) - center);
            }
        } else if (std::abs(glm::dot(glm::normalize(x), z)) > .98f) {
            z = {0, 1, 0};
        }
        const auto y = glm::cross(z, x);
        if (glm::length(y) > 1.e-8f) {
            const glm::mat3 axes{
                glm::normalize(x), glm::normalize(y), glm::normalize(glm::cross(x, y))};
            auto& r = part_pivot_->rotation_;
            glm::extractEulerAngleXYZ(glm::mat4(axes), r.x_, r.y_, r.z_);
        }
    }
    const auto start         = Nerion::Detail::LocalTransform(*part_pivot_);
    const auto local         = glm::inverse(world);
    const auto relative      = glm::inverse(start) * world;
    using Stage              = Nerion::EditorControl::Stage;
    using Phase              = TransformChanged::Phase;
    transformer_->on_change_ = [weak  = events_,
                                pivot = part_pivot_,
                                ids,
                                cage,
                                local,
                                relative,
                                start,
                                index = input_.active_,
                                moved = false](Stage stage, Nerion::ControlHandle) mutable {
        if (stage == Stage::BEGIN) {
            moved = false;
            return;
        }
        const auto now     = Nerion::Detail::LocalTransform(*pivot);
        const bool changed = now != start;
        if (!changed && !moved) {
            return;
        }
        moved            = true;
        const auto phase = stage == Stage::CHANGE           ? Phase::PREVIEW
                           : stage == Stage::END && changed ? Phase::COMMIT
                                                            : Phase::CANCEL;
        if (const auto bus = weak.lock()) {
            bus->Publish(PartDrag{index, phase, cage, ids, local * now * relative});
        }
    };
    return true;
}
}
