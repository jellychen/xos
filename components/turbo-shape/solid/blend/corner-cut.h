/**
 * @file corner-cut.h
 * @brief Describes one tetrahedral corner cut in the source body's numbering.
 * @details Adapted from SolidCore vertex_chamfer. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_CORNER_CUT_H
#define TS_SOLID_BLEND_CORNER_CUT_H

#include <array>
#include <cstdint>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Three edge contacts, an oriented cut plane and a containing tetrahedral tool.
 */
struct CornerCut {
    /**
     * @brief Picked vertex and incident edges in world-axis setback order.
     */
    std::uint32_t vertex_{};
    glm::uvec3    edges_{};

    /**
     * @brief Cut points along the three edges and the outward plane facing the removed tip.
     * Plane coordinates represent dot(xyz, position) = w.
     */
    std::array<glm::dvec3, 3> points_{};
    glm::dvec4                plane_{};

    /**
     * @brief Four outward tool half-spaces. Their interiors satisfy dot(xyz, position) <= w.
     */
    std::array<glm::dvec4, 4> tool_{};

    /**
     * @brief Expected removed volume and area of the triangular replacement face.
     */
    double volume_ = 0., area_ = 0.;
};

}

#endif
