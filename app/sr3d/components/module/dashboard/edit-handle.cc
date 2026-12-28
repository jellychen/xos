/**
 * @file edit-handle.cc
 * @brief Project a signed extrusion or inset distance into the selected object's basis.
 */
#include "renderer.h"
#include "app/sr3d/components/module/surface/extrusion-handles.h"
#include "components/nerion/scene/object-transform.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/scene/scene.h"
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include "components/nerion/scene/camera/axes.h"
#include "components/nerion/scene/camera/projection.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Use the same normal and center for extrusion, inset and bevel handles.
 * @return True when the region has a usable axis.
 */
bool DashboardRenderer::PrepareHandle() {
    const auto cage = CageFor(input_.active_);
    if (!cage || !HandleFrame(*cage, input_.parts_)) {
        return false;
    }
    handle_width_ = 0;
    haft_         = helpers_->CreateChild<Nerion::Haft>();
    haft_->depth_drag_ = true;
    OrientHandle();
    return true;
}

bool DashboardRenderer::HandleFrame(const Cage& cage, const PartIds& parts) {
    const auto& entry = entries_[input_.active_];
    const auto  world = Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
    glm::vec3   center{}, direction{};
    vertex_limit_ = 0;
    const bool vertex = input_.domain_ == 0 && (input_.handle_tool_ == MeshHandle::BEVEL ||
                                                input_.handle_tool_ == MeshHandle::ROUND);
    if (!SelectionAxis(cage, input_.domain_, parts, center, direction,
                       vertex ? &vertex_limit_ : nullptr)) {
        return false;
    }
    const auto axis = glm::mat3(world) * direction;
    if (!(glm::length(axis) > 1.e-6f)) {
        return false;
    }
    handle_origin_ = world * glm::vec4(center, 1);
    handle_axis_   = axis;
    return true;
}

// Mesh grips retain their geometric axis. Only CAD guides use screen proxies.
glm::vec3 DashboardRenderer::LeverAxis(glm::vec3 base) const {
    if (!input_.surface_) {
        return handle_axis_;
    }
    auto axis = handle_axis_;
    if (camera_) {
        const auto      pose = camera_->Pose();
        const auto      axes = Nerion::Detail::CameraAxes(pose);
        const glm::vec3 eye{pose.eye_.x_, pose.eye_.y_, pose.eye_.z_};
        const auto      ray = camera_->IsOrthographic() ? axes[2] : glm::normalize(base - eye);
        if (std::abs(glm::dot(ray, glm::normalize(axis))) > .96f) {
            axis = axes[1] * glm::length(axis);
        }
    }
    return axis;
}

void DashboardRenderer::OrientHandle() {
    if (!haft_ || haft_->Active() != Nerion::ControlHandle::NONE ||
        (reverse_haft_ && reverse_haft_->Active() != Nerion::ControlHandle::NONE)) {
        return;
    }
    const auto base = handle_origin_;
    const auto axis = LeverAxis(base);
    if (reverse_haft_) {
        const auto& op = input_.surface_->op_;
        PlaceExtrusionHandles(
            *haft_,
            *reverse_haft_,
            base,
            reverse_origin_,
            axis,
            LeverAxis(reverse_origin_),
            surface_gesture_.HandleSpan(op.amount_ + op.secondary_));
        return;
    }
    haft_->SetPositionInfo({base.x, base.y, base.z}, {axis.x, axis.y, axis.z});
    haft_->SetSize(haft_->centered_ ? 21 : haft_->guide_ ? 52 : 42);
    if (input_.surface_) {
        return;
    }
    const auto  cage    = input_.objects_[input_.active_].version_ ? CageFor(input_.active_)
                                                                   : entries_[input_.active_].cage_;
    const float divisor = glm::dot(handle_axis_, handle_axis_);

    using Stage       = Nerion::EditorControl::Stage;
    using Phase       = TransformChanged::Phase;
    haft_->on_change_ = [weak   = events_,
                         handle = std::weak_ptr(haft_),
                         individual = face_individual_,
                         cage,
                         index = input_.active_,
                         base,
                         axis,
                         divisor,
                         limit   = vertex_limit_,
                         initial = handle_width_,
                         moved   = false](Stage stage, Nerion::ControlHandle) mutable {
        if (stage == Stage::BEGIN) {
            moved = false;
            return;
        }
        const auto item = handle.lock();
        const auto bus  = weak.lock();
        if (!item || !bus) {
            return;
        }
        const auto& p        = item->position_;
        const auto  distance = glm::dot(glm::vec3(p.x_, p.y_, p.z_) - base, axis) / divisor;
        const auto  offset   = std::round(distance * 1000.f) * .001f;
        auto amount = initial + offset;
        if (limit > 0 && std::abs(amount) >= limit) {
            amount = std::copysign(limit, amount);
            const auto stop = base + axis * (amount - initial);
            item->position_.Set(stop.x, stop.y, stop.z);
        }
        if (!moved && offset == 0) {
            return;
        }
        moved            = true;
        const auto phase = stage == Stage::CHANGE               ? Phase::PREVIEW
                           : stage == Stage::END && amount != 0 ? Phase::COMMIT
                                                                : Phase::CANCEL;
        bus->Publish(PartDrag{
            .object_   = index,
            .phase_    = phase,
            .source_   = cage,
            .vertices_ = {},
            .amount_   = amount,
            .individual_ = *individual});
    };
}
}
