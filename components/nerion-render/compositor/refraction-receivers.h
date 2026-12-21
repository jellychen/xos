/**
 * @file refraction-receivers.h
 * @brief Locate finite planar backdrop receivers for high-quality solid glass.
 */

#ifndef NXR_RENDER_COMPOSITOR_REFRACTION_RECEIVERS_H
#define NXR_RENDER_COMPOSITOR_REFRACTION_RECEIVERS_H

#include "../adapter/draw.h"
#include "../adapter/scene-lighting.h"
#include "../scene/geometry.h"

#include <algorithm>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Find a conservative far depth of opaque objects in the transmitted view.
 * @param opaque Draws before the transmission boundary.
 * @param view World-to-camera matrix with forward along negative Z.
 * @return Maximum depth in view units, zero for a clear view or negative for unknown bounds.
 */
[[nodiscard]] inline float RefractionDepth(
    std::span<const Draw> opaque,
    const Matrix&         view) noexcept {
    /*
     * A clear background belongs to primary rays. When no opaque object can be
     * behind a glass sample, the transmitted ray should see the environment.
     * Preserve the screen capture when deformation invalidates static bounds.
     */
    float farthest = 0;
    for (const auto& draw : opaque) {
        if (draw.environment_background_ || !draw.Material().color_write_) {
            continue;
        }
        if (!draw.geometry_ || draw.pose_ || !draw.geometry_->LocalBounds() ||
            draw.Material().ForwardSurface().displacement_map_) {
            return -1;
        }

        /*
         * Project the local bounding box onto the camera depth row without
         * multiplying eight corners or constructing an intermediate world box.
         */
        const auto& bounds    = *draw.geometry_->LocalBounds();
        const auto  transform = view * draw.model_;
        float       z         = transform[3].z;
        z += std::min(transform[0].z * bounds.minimum_.x_, transform[0].z * bounds.maximum_.x_);
        z += std::min(transform[1].z * bounds.minimum_.y_, transform[1].z * bounds.maximum_.y_);
        z += std::min(transform[2].z * bounds.minimum_.z_, transform[2].z * bounds.maximum_.z_);
        farthest = std::max(farthest, -z);
    }
    return farthest;
}

/**
 * @brief Store the broadest thin opaque backdrop along each world axis in the View uniforms.
 * @param opaque Camera-visible packets before the transmission boundary.
 * @param lighting View block used when projecting a ray leaving a curved dielectric.
 * @details These bounded planes estimate the distance to the opaque backdrop. Bent, displaced
 * and animated receivers cannot reliably be represented by a plane and use the regular capture.
 */
inline void FindRefractionReceivers(std::span<const Draw> opaque, SceneLighting& lighting) {
    glm::vec3 areas{0};
    for (const auto& item : opaque) {
        if (!item.geometry_ || item.pose_ || item.environment_background_ ||
            item.geometry_->Topology() != PrimitiveTopology::TRIANGLES ||
            item.geometry_->DrawElementCount() > 36 || !item.Material().color_write_ ||
            item.Material().Transparent() || !item.geometry_->LocalBounds()) {
            continue;
        }
        const auto* surface = item.Material().Standard();
        if (surface && (surface->displacement_map_ || surface->alpha_test_ > 0)) {
            continue;
        }
        const auto&     b = *item.geometry_->LocalBounds();
        const glm::vec3 half{
            (b.maximum_.x_ - b.minimum_.x_) * 0.5f,
            (b.maximum_.y_ - b.minimum_.y_) * 0.5f,
            (b.maximum_.z_ - b.minimum_.z_) * 0.5f};
        const auto radius = glm::abs(glm::vec3(item.model_[0])) * half.x +
                            glm::abs(glm::vec3(item.model_[1])) * half.y +
                            glm::abs(glm::vec3(item.model_[2])) * half.z;
        const int axis =
            radius.x < radius.y ? (radius.x < radius.z ? 0 : 2) : (radius.y < radius.z ? 1 : 2);
        const float u = radius[(axis + 1) % 3];
        const float v = radius[(axis + 2) % 3];
        // Thick or tilted volumes have no single depth at which to sample a transmitted ray.
        if (radius[axis] > 0.08f * std::min(u, v) || u * v <= areas[axis]) {
            continue;
        }
        const auto center =
            glm::vec3(item.model_ * glm::vec4{b.center_.x_, b.center_.y_, b.center_.z_, 1});
        lighting.refraction_min_[axis] = {center - radius, 1};
        lighting.refraction_max_[axis] = {center + radius, 0};
        areas[axis]                    = u * v;
    }
    // The single uniform test skips curvature estimation when the backdrop has no usable planes.
    lighting.refraction_max_[0].w = areas != glm::vec3{0} ? 1.0f : 0.0f;
}

}  // namespace XOS::Nerion::Detail
#endif
