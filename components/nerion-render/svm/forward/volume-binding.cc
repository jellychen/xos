/**
 * @file volume-binding.cc
 * @brief Evaluate homogeneous transmittance once per visible placement.
 */

#include "volume-binding.h"
#include "../../adapter/scene-lighting.h"
#include "../../scene/geometry-bounds.h"
#include "../../scene/material/surface.h"

#include <glm/exponential.hpp>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Estimate the camera path through the center of a bounded homogeneous medium.
 * @param bounds Geometry-local bounds before the instance transform.
 * @param model Local-to-world transform including nonuniform scale.
 * @param lighting Camera orientation and world-space eye.
 * @return World length for a closed slab, zero for degenerate transforms or empty bounds.
 */
float VolumeChord(
    const GeometryBounds& bounds,
    const Matrix&         model,
    const SceneLighting&  lighting) {
    const glm::mat3 basis{model};
    if (glm::determinant(basis) == 0) {
        return 0;
    }
    const auto vector = [](Vec3 p) { return glm::vec3{p.x_, p.y_, p.z_}; };
    const auto size   = vector(bounds.maximum_) - vector(bounds.minimum_);
    const auto center = glm::vec3{
        model * glm::vec4{vector(bounds.center_), 1}
    };
    const auto eye       = glm::vec3{lighting.camera_} - center;
    const auto direction = lighting.eye_direction_.w > 0 ? glm::vec3{lighting.eye_direction_} : eye;
    if (!(glm::dot(direction, direction) > 0)) {
        return 0;
    }
    /*
     * Preserve the world ray parameter after transforming into object space.
     * Parallel faces impose no upper bound on the length of this chord.
     */
    const auto local    = glm::abs(glm::inverse(basis) * glm::normalize(direction));
    float      distance = std::numeric_limits<float>::infinity();
    for (int axis = 0; axis != 3; ++axis) {
        if (local[axis] > 0) {
            distance = std::min(distance, size[axis] / local[axis]);
        }
    }
    return std::isfinite(distance) ? std::max(0.f, distance) : 0.f;
}

}

/**
 * @brief Apply a homogeneous volume to one forward placement without mutating the graph.
 * @param material Private draw snapshot.
 * @param bounds Mesh-local geometry bounds.
 * @param model Instance transform including the parent hierarchy.
 * @param lighting View and projection geometry for the current pass.
 * @param nearPlane Distance from the eye to the camera near plane.
 * @param rigid Whether the bounds still enclose all deformed vertices.
 * @pre The draw has a standard material with an attached medium.
 */
void BindForwardVolume(
    MeshMaterial&         material,
    const GeometryBounds* bounds,
    const Matrix&         model,
    const SceneLighting&  lighting,
    float                 nearPlane,
    bool                  rigid) {
    auto*       surface    = material.Standard();
    const auto  extinction = surface->volume_absorption_;
    const float length     = bounds ? VolumeChord(*bounds, model, lighting) : surface->thickness_;
    if (surface->volume_only_) {
        /*
         * Draw one front face after opaque shading. Multiply the destination
         * by transmittance, preserving coverage and depth for later draws.
         */
        const auto filter  = glm::exp(-extinction * length);
        auto       basic   = static_cast<const MeshBasicMaterial&>(material).CopyRenderState();
        basic.color_       = Color{filter.x, filter.y, filter.z, 1.f};
        material           = MeshMaterial{std::move(basic)};
        material.blending_ = MaterialBlendMode::MULTIPLY;
        material.side_     = MaterialSide::FRONT;
        material.depth_write_override_ = false;
        return;
    }
    /*
     * Each boundary already accounts for both interfaces. If the complete
     * mesh lies beyond the near plane, the nearest visible crossing must be
     * an entry face. Drawing the exit into a second backdrop would absorb
     * the same interval twice. Retain both faces for clipped or moving bounds.
     */
    if (rigid && bounds && IsOpticalBoundary(surface->microfacet_) &&
        material.Side() == MaterialSide::DOUBLE && !surface->displacement_map_ &&
        !surface->closures_ && !material.Transparent() && !material.wireframe_) {
        const auto  view = lighting.world_to_view_ * model;
        const float nearest =
            -view[3].z -
            std::max(view[0].z * bounds->minimum_.x_, view[0].z * bounds->maximum_.x_) -
            std::max(view[1].z * bounds->minimum_.y_, view[1].z * bounds->maximum_.y_) -
            std::max(view[2].z * bounds->minimum_.z_, view[2].z * bounds->maximum_.z_);
        if (nearest > nearPlane) {
            material.side_ = MaterialSide::FRONT;
        }
    }
    /*
     * A graph filters both direct and indirect transmission, even when the
     * backdrop comes from the sky. Store one integrated filter for this draw.
     * The standard physical fallback integrates its own refracted ray length.
     */
    const bool graph               = surface->closures_ || surface->ForwardScattering() != 0;
    const auto color               = glm::exp(-extinction * (graph ? length : 1.f));
    surface->attenuation_color_    = {color.x, color.y, color.z, 1.f};
    surface->attenuation_distance_ = 1.f;
    surface->volume_filter_        = graph;
}

}
