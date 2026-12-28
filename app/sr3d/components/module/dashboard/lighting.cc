/**
 * @file lighting.cc
 * @brief Synchronize Sr3D lighting with Nerion without modifying authored meshes.
 */
#include "renderer.h"
#include "render-quality.h"
#include "light-source.h"
#include "components/nerion/scene/group.h"
#include "app/sr3d/model/panorama.h"
#include "components/nerion/renderable/light-gizmo.h"
#include "components/nerion/scene/light/ambient.h"
#include "components/nerion/scene/material/standard.h"
#include "components/nerion/scene/material/surface.h"
#include "components/nerion/scene/scene.h"
#include <cmath>
#include <numbers>

namespace XOS::Sr3d::Detail {

/**
 * @brief Preserve the inspection and sculpt materials outside lit workspaces.
 * @param rig Requested light properties.
 * @param selected Active source index or -1.
 * @param guides Show selectable helpers in the object workspace.
 */
void DashboardRenderer::SetLighting(const Lighting& rig, int selected, bool guides) {
    if (!rig.enabled_) {
        if (ambient_) {
            for (const auto& light : light_guides_) {
                scene_->Remove(*light->Emitter());
                helpers_->Remove(*light);
            }
            light_guides_.clear();
            scene_->Remove(*ambient_);
            ambient_.reset();
            scene_->environment_.reset();
            if (displayed_matcap_ < 0) {
                scene_->ClearOverrideMaterial();
            }
        }
        return;
    }
    if (!ambient_) {
        ambient_ = scene_->CreateChild<Nerion::AmbientLight>();
        Nerion::MeshStandardMaterial material;
        material.color_     = {.72f, .78f, .86f, 1.f};
        material.metalness_ = .04f;
        material.roughness_ = .48f;
        material.side_      = Nerion::MaterialSide::DOUBLE;
        scene_->SetOverrideMaterial(Nerion::MeshMaterial(material));
        scene_->environment_shadows_enabled_ = input_.high_quality_;
    }
    /*
     * Apply the Y-up to Z-up conversion before the world-space turn about Z.
     * Rotation and intensity only affect uniforms, never the filtered texture.
     */
    scene_->environment_rotation_.Set(
        90 * LightUnits::kDegree, 0, rig.rotation_ * LightUnits::kDegree, Nerion::EulerOrder::ZXY);
    ambient_->color_               = LightUnits::Tint(rig.ambient_);
    ambient_->intensity_           = rig.ambient_on_ ? rig.energy_ * .01f : 0.f;
    scene_->environment_           = rig.panorama_ && rig.ibl_on_ ? rig.panorama_->map_ : nullptr;
    scene_->environment_intensity_ = scene_->environment_ ? rig.ibl_energy_ * .01f : 0.f;
    const auto& old                = input_.lighting_.lamps_;
    for (std::size_t i = 0; i < light_guides_.size(); ++i) {
        auto& node = light_guides_[i];
        if (i < rig.lamps_.size() && i < old.size()) {
            const auto& lamp     = rig.lamps_[i];
            auto        geometry = old[i];
            geometry.color_      = lamp.color_;
            geometry.energy_     = lamp.energy_;
            geometry.hidden_     = lamp.hidden_;
            if (geometry == lamp) {
                if (lamp.energy_ != old[i].energy_ || lamp.color_ != old[i].color_) {
                    const auto source = LightUnits::Source(lamp);
                    node->SetRadiance(source.color_, source.intensity_);
                }
                continue;
            }
        }
        scene_->Remove(*node->Emitter());
        helpers_->Remove(*node);
        node.reset();
    }
    light_guides_.resize(rig.lamps_.size());
    for (std::size_t i = 0; i < rig.lamps_.size(); ++i) {
        auto& node = light_guides_[i];
        if (!node) {
            node = helpers_->CreateChild<Nerion::LightGizmo>(LightUnits::Source(rig.lamps_[i]));
            node->translation_radius_ = kTransformRadius;
            FitShadow(*node->Emitter(), rig.lamps_[i].distance_);
            scene_->Add(node->Emitter());
        }
        node->Emitter()->visible_ = !rig.lamps_[i].hidden_;
        node->visible_            = guides && node->Emitter()->visible_;
        node->selected_           = selected == static_cast<int>(i);
        if (node->selected_ && !light_start_) {
            light_pivot_->position_ = node->Emitter()->position_;
        }
    }
}

/**
 * @brief Arbitrate overlapping light icons by eye depth in both projections.
 * @param point Logical point within the viewport.
 * @param size Current logical viewport size.
 * @return Closest symbol with its actual screen anchor and offscreen status.
 */
std::optional<LightFeedback> DashboardRenderer::PickLight(SkPoint point, SkSize size) const {
    if (!camera_ || light_guides_.empty() || size.isEmpty()) {
        return {};
    }
    const Nerion::Detail::CameraViewport view{
        *camera_, size.width() / size.height(), {size.width(), size.height()}
    };
    // Ignore guides hidden by the scene tree, even if their last projection is available.
    std::optional<LightFeedback> match;
    auto                         nearest = view.far_;
    for (int i = 0; i < static_cast<int>(light_guides_.size()); ++i) {
        if (!light_guides_[i]->visible_) {
            continue;
        }
        const auto hit = light_guides_[i]->Layout(view);
        if (hit && hit->depth_ < nearest && hit->Contains({point.x(), point.y()})) {
            nearest = hit->depth_;
            match   = LightFeedback{
                  {Nerion::LightGrip::Kind::POSITION, hit->center_, {}, 0.f, hit->pinned_},
                input_.lighting_.lamps_[i],
                i,
                false,
                i == input_.active_light_
            };
        }
    }
    return match;
}
}
