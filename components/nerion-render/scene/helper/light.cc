/**
 * @file light.cc
 * @brief Visualize the light transforms and aiming conventions used during scene collection.
 */

#include "directional-light.h"
#include "hemisphere-light.h"
#include "point-light.h"
#include "spot-light.h"
#include "segments.h"
#include "../primitive/sphere.h"
#include "../primitive/wireframe.h"

#include <glm/geometric.hpp>
#include <cmath>
#include <numbers>

namespace XOS::Nerion {
namespace {

using Detail::HelperVector;
using Detail::Segments;

/**
 * @brief Choose a stable perpendicular axis at both poles.
 * @param forward Unit light direction.
 * @return Unit vector across the cone, square or equator.
 */
glm::vec3 Across(glm::vec3 forward) {
    const glm::vec3 reference =
        std::abs(forward.y) > 0.999f ? glm::vec3{0, 0, 1} : glm::vec3{0, 1, 0};
    return glm::normalize(glm::cross(reference, forward));
}

/**
 * @brief Resolve a target authored in the light parent's coordinate space.
 * @param light Source whose parent may move or rotate.
 * @param target Parent-relative aim point.
 * @return World-space aim point used by directional and spot light collection.
 */
glm::vec3 Target(const Object3D& light, Vec3 target) {
    return HelperVector(light.Parent() ? light.Parent()->LocalToWorld(target) : target);
}

/**
 * @brief Connect a rectangular outline using the supplied world-space half axes.
 * @param edges Destination geometry in parent space.
 * @param center Emitter origin.
 * @param x Half width.
 * @param y Half height.
 */
void Rectangle(Segments& edges, glm::vec3 center, glm::vec3 x, glm::vec3 y) {
    edges.Add(center - x + y, center + x + y);
    edges.Add(center + x + y, center + x - y);
    edges.Add(center + x - y, center - x - y);
    edges.Add(center - x - y, center - x + y);
}

}  // namespace

/**
 * @brief Draw a square facing the target and a segment to the target.
 * @param light Weakly observed source. Call Update after changing its pose or parameters.
 * @param size Positive square half width in scene units.
 * @param color Optional override. Omit to follow the light's own tint.
 */
DirectionalLightHelper::DirectionalLightHelper(
    const std::shared_ptr<const DirectionalLight>& light,
    float                                          size,
    std::optional<Color>                           color)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()),
      color_(color),
      light_(light),
      size_(Detail::HelperExtent(size)) {
    material_.fog_ = false;
    Update();
}

/**
 * @brief Rebuild the directional light guide using current world transforms.
 */
void DirectionalLightHelper::Update() {
    const auto light = light_.lock();
    Segments   edges;
    if (!light) {
        SetGeometry(edges.Build(Parent()));
        return;
    }
    const auto origin = HelperVector(light->WorldPosition());
    const auto target = Target(*light, light->target_);
    const auto delta  = target - origin;
    const auto axis   = glm::length(delta) > 0 ? glm::normalize(delta) : glm::vec3{0, 0, 1};
    const auto x      = Across(axis) * size_;
    Rectangle(edges, origin, x, glm::cross(axis, x));
    edges.Add(origin, target);
    SetGeometry(edges.Build(Parent()));
    material_.color_ = color_.value_or(light->color_);
}

/**
 * @brief Show the range, cone angle and aim of a spot light.
 * @param light Weakly observed source. Call Update after changing its pose or parameters.
 * @param color Optional override. Omit to follow the light's own tint.
 */
SpotLightHelper::SpotLightHelper(
    const std::shared_ptr<const SpotLight>& light,
    std::optional<Color>                    color)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()), color_(color), light_(light) {
    material_.fog_ = false;
    Update();
}

/**
 * @brief Rebuild the spot light guide using current world transforms.
 */
void SpotLightHelper::Update() {
    const auto light = light_.lock();
    Segments   edges;
    if (!light) {
        SetGeometry(edges.Build(Parent()));
        return;
    }
    const auto origin = HelperVector(light->WorldPosition());
    const auto delta  = Target(*light, light->target_) - origin;
    /*
     * A coincident target has no valid light direction. The unit cone's four
     * generators and central ray otherwise meet the 32-sided far ring.
     */
    if (glm::length(delta) > 0 && light->angle_ > 0) {
        const auto  axis   = glm::normalize(delta);
        const auto  x      = Across(axis);
        const auto  y      = glm::cross(axis, x);
        const float range  = light->distance_ > 0 ? light->distance_ : 1000.0f;
        const float radius = range * std::tan(light->angle_);
        const auto  center = origin + axis * range;
        const auto  rim    = [&](unsigned i) {
            const float angle = std::numbers::pi_v<float> * float(i % 32) / 16;
            return center + radius * (x * std::cos(angle) + y * std::sin(angle));
        };
        edges.Add(origin, center);
        for (unsigned i = 0; i < 32; ++i) {
            if (i % 8 == 0) {
                edges.Add(origin, rim(i));
            }
            edges.Add(rim(i), rim(i + 1));
        }
    }
    SetGeometry(edges.Build(Parent()));
    material_.color_ = color_.value_or(light->color_);
}

/**
 * @brief Display the position of a point light as a wire sphere.
 * @param light Weakly observed source. Call Update after changing its pose or parameters.
 * @param size Positive sphere radius in scene units.
 * @param color Optional override. Omit to follow the light's own tint.
 */
PointLightHelper::PointLightHelper(
    const std::shared_ptr<const PointLight>& light,
    float                                    size,
    std::optional<Color>                     color)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()),
      color_(color),
      light_(light),
      size_(Detail::HelperExtent(size)) {
    material_.fog_ = false;
    Update();
}

/**
 * @brief Rebuild the point light guide using current world transforms.
 */
void PointLightHelper::Update() {
    const auto light = light_.lock();
    Segments   edges;
    if (!light) {
        SetGeometry(edges.Build(Parent()));
        return;
    }
    const auto origin = HelperVector(light->WorldPosition());
    /*
     * Share only the immutable unit sphere topology. Each helper still owns
     * its display geometry and can track a different light or parent.
     */
    static const WireframeGeometry sphere{
        SphereGeometry{1, 4, 2}
    };
    const auto vertices = sphere.Vertices();
    const auto indices  = sphere.Indices();
    const auto point    = [&](std::size_t i) {
        const auto& v = vertices[indices.empty() ? i : indices[i]];
        return origin + HelperVector(v.position_) * size_;
    };
    const auto count = indices.empty() ? vertices.size() : indices.size();
    for (std::size_t i = 0; i < count; i += 2) {
        edges.Add(point(i), point(i + 1));
    }
    SetGeometry(edges.Build(Parent()));
    material_.color_ = color_.value_or(light->color_);
}

/**
 * @brief Show the sky and ground colors on opposite halves of an octahedron.
 * @param light Weakly observed source. Call Update after changing its pose or parameters.
 * @param size Positive octahedron radius in scene units.
 * @param color Optional override. Omit to follow the light's own tint.
 */
HemisphereLightHelper::HemisphereLightHelper(
    const std::shared_ptr<const HemisphereLight>& light,
    float                                         size,
    std::optional<Color>                          color)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()),
      color_(color),
      light_(light),
      size_(Detail::HelperExtent(size)) {
    material_.fog_ = false;
    Update();
}

/**
 * @brief Rebuild the hemisphere light guide using current world transforms.
 */
void HemisphereLightHelper::Update() {
    const auto light = light_.lock();
    Segments   edges;
    if (!light) {
        SetGeometry(edges.Build(Parent()));
        return;
    }
    const auto origin = HelperVector(light->WorldPosition());
    /*
     * The lighting equation uses the light's direction from the world origin.
     * Only the two poles differ in tint when no override is present.
     */
    const auto      axis = glm::length(origin) > 0 ? glm::normalize(origin) : glm::vec3{0, 1, 0};
    const auto      x    = Across(axis);
    const auto      y    = glm::cross(axis, x);
    const glm::vec3 ring[]{
        origin + size_ * x, origin + size_ * y, origin - size_ * x, origin - size_ * y};
    const Color sky    = color_.value_or(light->color_);
    const Color ground = color_.value_or(light->ground_color_);
    for (unsigned i = 0; i < 4; ++i) {
        edges.Add(origin + size_ * axis, ring[i], sky);
        edges.Add(origin - size_ * axis, ring[i], ground);
        edges.Add(ring[i], ring[(i + 1) % 4], sky, ground);
    }
    SetGeometry(edges.Build(Parent()));
    material_.color_ = Color{1, 1, 1};
}

}  // namespace XOS::Nerion
