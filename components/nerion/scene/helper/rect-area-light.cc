/**
 * @file rect-area-light.cc
 * @brief Display a rectangular light with an outline and a one-sided luminous panel.
 */

#include "rect-area-light.h"
#include "segments.h"
#include "../mesh.h"
#include "../object-transform.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>

namespace XOS::Nerion {
namespace {

/**
 * @brief Retain one closed RGB outline shared by every rectangular light.
 * @return Immutable unit square centered on the local XY plane.
 */
const std::shared_ptr<const Geometry>& Outline() {
    static const auto outline = Geometry::Snapshot(
        std::make_shared<const Geometry>(
            PrimitiveTopology::LINE_STRIP,
            std::vector<Vertex>{
                {{1, 1, 0}}, {{-1, 1, 0}}, {{-1, -1, 0}}, {{1, -1, 0}}, {{1, 1, 0}}}));
    return outline;
}

}  // namespace

/**
 * @brief Show the negative Z emitting side as a filled plane.
 * @param light Observed emitter. Calls to Update never extend its lifetime.
 * @param color Optional uniform display color independent of intensity.
 */
RectAreaLightHelper::RectAreaLightHelper(
    const std::shared_ptr<const RectAreaLight>& light,
    std::optional<Color>                        color)
    : Line(Outline(), Detail::HelperMaterial()), color_(color), light_(light) {
    material_.fog_ = false;
    MeshBasicMaterial face;
    face.side_              = MaterialSide::BACK;
    face.fog_               = false;
    static const auto plane = Geometry::Snapshot(Geometry::Plane(2, 2));
    panel_                  = CreateChild<Mesh>(plane, face);
    Update();
}

/**
 * @brief Cancel parent scale, apply the physical dimensions and clamp brightness at fixed hue.
 * @throws std::invalid_argument If the light axes or the parent transform are singular.
 */
void RectAreaLightHelper::Update() {
    const auto light = light_.lock();
    if (!light) {
        SetGeometry(Detail::Segments{}.Build());
        panel_->visible_ = false;
        return;
    }
    /*
     * Light size is authored in scene units. Strip inherited scale from the
     * axes, then express the panel in the space where this guide was attached.
     */
    auto local = Detail::WorldTransform(*light);
    for (unsigned axis = 0; axis < 3; ++axis) {
        const auto length = Detail::HelperExtent(glm::length(glm::vec3{local[axis]}));
        local[axis] /= length;
    }
    local[0] *= Detail::HelperExtent(light->width_) * 0.5f;
    local[1] *= Detail::HelperExtent(light->height_) * 0.5f;
    if (Parent()) {
        const auto parent      = Detail::WorldTransform(*Parent());
        const auto determinant = glm::determinant(parent);
        if (!std::isfinite(determinant) || determinant == 0) {
            throw std::invalid_argument("Rectangular helper parent must be invertible");
        }
        local = glm::inverse(parent) * local;
    }
    matrix_.emplace();
    std::copy_n(glm::value_ptr(local), 16, matrix_->begin());

    Color tint = light->color_;
    if (color_) {
        tint = *color_;
    } else {
        /*
         * Scale all channels together. Per-channel clipping would turn a bright
         * colored emitter white and make its tint impossible to inspect.
         */
        const auto peak      = std::max({tint.r_, tint.g_, tint.b_});
        const auto intensity = std::max(0.0f, light->intensity_);
        const auto scale     = peak > 0 ? std::min(intensity, 1.0f / peak) : intensity;
        tint                 = {tint.r_ * scale, tint.g_ * scale, tint.b_ * scale};
    }
    material_.color_ = tint;
    auto& face       = panel_->GetMaterial();
    face.color_      = tint;
    face.MarkNeedsUpdate();
}

}  // namespace XOS::Nerion
