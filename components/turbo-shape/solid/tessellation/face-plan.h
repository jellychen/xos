/**
 * @file face-plan.h
 * @brief Stores one oriented display triangulation in the native parameters of its face.
 * @details C++20 adaptation of SolidCore solidcore-tess and cad-mesh. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_FACE_PLAN_H
#define TS_SOLID_TESSELLATION_FACE_PLAN_H

#include <cstdint>
#include <vector>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief A face and its evaluable surface, indexed in the original boundary order.
 */
struct FacePlan {
    /**
     * @brief Face and support indices in the display plan.
     */
    std::uint32_t face_ = 0, surface_ = 0;

    /**
     * @brief Native UV coordinates. Shared edge nodes come first.
     */
    std::vector<glm::dvec2> uv_;

    /**
     * @brief Exact positions of the boundary prefix, used in place of independently rounded lifts.
     */
    std::vector<glm::dvec3> fixed_;

    /**
     * @brief Outward triangles on local nodes and reversal of the surface normal.
     */
    std::vector<glm::uvec3> triangles_;
    bool                    flip_ = false;

    /**
     * @brief Tests a triangle against the local parameter array.
     * @param triangle Local corner indices.
     * @return True when every corner names a node.
     */
    [[nodiscard]] bool HasNodes(glm::uvec3 triangle) const noexcept {
        return triangle.x < uv_.size() && triangle.y < uv_.size() && triangle.z < uv_.size();
    }
};

}

#endif
