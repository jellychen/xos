/**
 * @file dxf-edge-points.h
 * @brief Stores endpoints and the admitted cardinal extrema of one DXF edge.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_DXF_EDGE_POINTS_H
#define TS_SOLID_IO_DXF_EDGE_POINTS_H

#include <array>
#include <span>

#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Fixed capacity storage for two vertices and up to four extrema.
 */
struct DxfEdgePoints {
    /**
     * @brief Endpoints followed by the extrema in cardinal order.
     */
    std::array<glm::dvec2, 6> points_{};
    /**
     * @brief Number of occupied slots.
     */
    unsigned count_ = 0;

    /**
     * @brief Views only the populated coordinates.
     * @return Borrowed coordinates valid while the result is alive.
     */
    [[nodiscard]] std::span<const glm::dvec2> Points() const& noexcept {
        return std::span(points_).first(count_);
    }

    /**
     * @brief Disallows a borrowed span on a temporary.
     */
    std::span<const glm::dvec2> Points() const&& = delete;
};
}

#endif
