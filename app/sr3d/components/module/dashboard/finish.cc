/**
 * @file finish.cc
 * @brief Bind per-object render surfaces and reuse decoded maps throughout a slider gesture.
 */
#include "renderer.h"
#include "finish-material.h"
#include "remesh-layer.h"
#include "components/nerion/scene/scene.h"
#include "components/nerion/scene/camera/viewport.h"
#include "components/nerion/scene/camera/axes.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/material/standard.h"
#include "components/nerion/scene/texture.h"
#include <cmath>
#include <numbers>

namespace XOS::Sr3d::Detail {

/** @brief Own the original assignments only while the corresponding render entry is active. */
class FinishStyle final {
    struct Target {
        std::weak_ptr<Nerion::Mesh>       node_;
        Nerion::MeshMaterial              original_;
        std::vector<Nerion::MeshMaterial> groups_;
        bool                              cast_, receive_;
        std::shared_ptr<Nerion::Mesh>     reference_;
    };

    std::vector<Target>                   targets_;
    FinishMaterial                        material_;
    std::optional<Finish>                 last_;
    std::shared_ptr<Nerion::MeshMaterial> current_, baseline_;

    /** @brief Walk the document subtree once. Helpers are attached to a separate scene. */
    void Collect(const std::shared_ptr<Nerion::Object3D>& node) {
        if (auto mesh = std::dynamic_pointer_cast<Nerion::Mesh>(node)) {
            targets_.push_back(
                {mesh,
                 mesh->GetMaterial(),
                 mesh->materials_,
                 mesh->cast_shadow_,
                 mesh->receive_shadow_});
            mesh->cast_shadow_    = true;
            mesh->receive_shadow_ = true;
        }
        for (const auto& child : node->Children()) {
            Collect(child);
        }
    }

public:

    explicit FinishStyle(const std::shared_ptr<Nerion::Object3D>& root) {
        Collect(root);
    }

    ~FinishStyle() {
        ClearSplit();
        for (auto& target : targets_) {
            if (auto mesh = target.node_.lock()) {
                mesh->cast_shadow_    = target.cast_;
                mesh->receive_shadow_ = target.receive_;
                mesh->SetMaterial(target.original_);
                mesh->materials_ = std::move(target.groups_);
            }
        }
    }

    /** @brief Remove the comparison subtree without touching any of the authored mesh buffers. */
    void ClearSplit() {
        if (!baseline_) {
            return;
        }
        for (auto& target : targets_) {
            if (target.reference_) {
                target.reference_->Remove();
                target.reference_.reset();
            }
        }
        current_->clipping_.SetPlanes({});
        current_->MarkNeedsUpdate();
        baseline_.reset();
    }

    /** @brief Pair opposing half-spaces. Both views share the live geometry and camera. */
    void Split(Nerion::ClippingPlane plane) {
        if (!current_) {
            return;
        }
        if (!baseline_) {
            baseline_ = std::make_shared<Nerion::MeshMaterial>(
                FinishMaterial{}.Build(Recipe(FinishKind::METAL)));
            for (auto& target : targets_) {
                if (auto mesh = target.node_.lock()) {
                    target.reference_ =
                        mesh->CreateChild<Nerion::Mesh>(mesh->GetGeometry(), baseline_);
                    target.reference_->cast_shadow_    = true;
                    target.reference_->receive_shadow_ = true;
                }
            }
        }
        current_->clipping_.SetPlanes({&plane, 1});
        current_->MarkNeedsUpdate();
        plane.normal_   = {-plane.normal_.x_, -plane.normal_.y_, -plane.normal_.z_};
        plane.constant_ = -plane.constant_;
        baseline_->clipping_.SetPlanes({&plane, 1});
        baseline_->MarkNeedsUpdate();
    }

    /** @brief Keep authored values separate from reversible hover and slider previews. */
    void Apply(const Finish& f) {
        if (last_ && *last_ == f) {
            return;
        }
        auto p = material_.Build(f);
        if (baseline_) {
            p.clipping_ = current_->clipping_;
        }
        current_ = std::make_shared<Nerion::MeshMaterial>(p);
        for (auto& target : targets_) {
            if (auto mesh = target.node_.lock()) {
                mesh->SetMaterial(current_);
            }
        }
        last_ = f;
    }
};

void DashboardRenderer::UpdateComparison(int position) {
    scene_->local_clipping_enabled_ = position > 0;
    if (input_.active_ < 0 || std::size_t(input_.active_) >= entries_.size()) {
        return;
    }
    const auto& style = entries_[input_.active_].finish_;
    if (!style && !remesh_layer_) {
        return;
    }
    if (!position) {
        if (style) {
            style->ClearSplit();
        }
        return;
    }
    if (!camera_ || wire_size_.isEmpty()) {
        return;
    }
    const Nerion::Detail::CameraViewport lens{*camera_, wire_size_.width() / wire_size_.height()};
    const auto                           axes = Nerion::Detail::CameraAxes(lens.pose_);
    const auto                           eye  = lens.pose_.eye_;
    const float x = std::lerp(lens.bounds_[0], lens.bounds_[1], position / 1000.f);
    const auto  normal =
        lens.orthographic_ ? axes[0] : glm::normalize(axes[0] - axes[2] * (x / lens.near_));
    const float distance = glm::dot(normal, glm::vec3(eye.x_, eye.y_, eye.z_));
    const Nerion::ClippingPlane plane{
        {normal.x, normal.y, normal.z}, -distance - (lens.orthographic_ ? x : 0.f)};
    if (remesh_layer_) {
        remesh_layer_->Split(plane);
    } else {
        style->Split(plane);
    }
}

void DashboardRenderer::PreviewFinish(int object, const Finish& finish) {
    if (object < 0 || std::size_t(object) >= entries_.size() ||
        std::size_t(object) >= input_.objects_.size() || input_.objects_[object].reference_) {
        return;
    }
    auto& entry = entries_[object];
    if (!entry.finish_) {
        entry.finish_ = std::make_shared<FinishStyle>(entry.root_);
    }
    entry.finish_->Apply(finish);
}
}
