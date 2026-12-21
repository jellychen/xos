/**
 * @file segments.h
 * @brief Assemble independent helper segments with linear endpoint colors.
 */

#ifndef NXR_RENDER_SCENE_HELPER_SEGMENTS_H
#define NXR_RENDER_SCENE_HELPER_SEGMENTS_H

#include "../geometry.h"
#include "../object-3d.h"
#include "../object-transform.h"
#include "../../renderable/line.h"

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/vec3.hpp>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Use RGB vertex colors like the stock helpers, leaving opacity under material control.
 * @return Untextured line settings suitable for an opaque or transparent guide.
 */
[[nodiscard]] inline LineBasicMaterial HelperMaterial() {
    LineBasicMaterial material;
    material.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::OPAQUE_ALPHA;
    return material;
}

/**
 * @brief Build a complete replacement before publishing it to a Line.
 * @details Call Add for each edge followed by one Build, including for empty sources.
 */
class Segments final {
public:

    /**
     * @brief Append one gradient edge in helper space.
     * @param a Start point.
     * @param b End point.
     * @param start Linear color at a.
     * @param end Linear color at b.
     */
    void Add(glm::vec3 a, glm::vec3 b, Color start, Color end) {
        vertices_.push_back({
            .position_ = {a.x, a.y, a.z}
        });
        vertices_.push_back({
            .position_ = {b.x, b.y, b.z}
        });
        colors_.push_back(start);
        colors_.push_back(end);
    }

    /**
     * @brief Append a uniformly colored segment.
     * @param a Start point.
     * @param b End point.
     * @param color Linear multiplier for the line material.
     */
    void Add(glm::vec3 a, glm::vec3 b, Color color = {1, 1, 1}) {
        Add(a, b, color, color);
    }

    /**
     * @brief Move both streams into the same geometry snapshot.
     * @param parent Parent of world-space guides. Leave null for local geometry.
     * @return Owner of the independent segments, safe to retain across updates.
     * @throws std::invalid_argument If the parent transform is singular.
     */
    [[nodiscard]] std::shared_ptr<const Geometry> Build(const Object3D* parent = nullptr) {
        /*
         * Convert world endpoints only once per update. A transformed container
         * must not apply its own pose a second time during scene traversal.
         */
        if (parent && !vertices_.empty()) {
            const auto  world       = WorldTransform(*parent);
            const float determinant = glm::determinant(world);
            if (!std::isfinite(determinant) || determinant == 0) {
                throw std::invalid_argument("Helper parent must have an invertible transform");
            }
            const auto local = glm::inverse(world);
            for (auto& vertex : vertices_) {
                auto&      p = vertex.position_;
                const auto v = local * glm::vec4{p.x_, p.y_, p.z_, 1};
                p.Set(v.x, v.y, v.z);
            }
        }
        return std::make_shared<Geometry>(
            PrimitiveTopology::LINE_SEGMENTS,
            std::move(vertices_),
            std::vector<std::uint32_t>{},
            std::vector<SkinVertex>{},
            std::vector<MorphTarget>{},
            std::vector<Geometry::SecondaryUv>{},
            std::move(colors_));
    }

private:

    /**
     * @brief Pairs of vertices and their matching per-endpoint tints.
     */
    std::vector<Vertex> vertices_;
    std::vector<Color>  colors_;
};

/**
 * @brief Convert the public scene vector to the GLM working representation.
 * @param value Point or direction in scene units.
 * @return The same components, without normalization.
 */
inline glm::vec3 HelperVector(Vec3 value) noexcept {
    return {value.x_, value.y_, value.z_};
}

/**
 * @brief Reject invalid helper extents before constructing any vertices.
 * @param value Radius, size or length in world units.
 * @return The validated positive input.
 * @throws std::invalid_argument For a nonpositive or nonfinite value.
 */
float HelperExtent(float value);

}  // namespace XOS::Nerion::Detail
#endif
