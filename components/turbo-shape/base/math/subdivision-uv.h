/**
 * @file subdivision-uv.h
 * @brief Optional packed texture coordinates for polygon refinement.
 */

#ifndef TS_BASE_MATH_SUBDIVISION_UV_H
#define TS_BASE_MATH_SUBDIVISION_UV_H

#include "vector.h"

#include <cmath>
#include <cstddef>
#include <span>

namespace XOS::TS {

/**
 * @brief Borrows either texture domain, both, or neither, only for the duration of the call.
 * @details Coordinates are unrestricted finite pairs. Corner order follows the input face loops.
 * Vertex coordinates never replace a seam on a separately supplied corner chart.
 */
struct SubdivisionUV {
    /**
     * @brief Optional single value per live control vertex in vertex order.
     */
    std::span<const glm::vec2> vertices_{};

    /**
     * @brief Optional value per occupied corner, concatenated in face traversal order.
     */
    std::span<const glm::vec2> corners_{};

    /**
     * @brief Detects the geometry-only path without touching any UV storage.
     * @return True when neither domain is provided.
     */
    [[nodiscard]] bool Empty() const noexcept {
        return vertices_.empty() && corners_.empty();
    }

    /**
     * @brief Checks a packed layer before starting a refinement transaction.
     * @param vertices Number of live geometric vertices.
     * @param corners Number of occupied corners excluding unpaired boundary sides.
     * @return True for absent or complete finite domains.
     */
    [[nodiscard]] bool Valid(size_t vertices, size_t corners) const noexcept {
        const auto valid = [](auto values, size_t count) {
            if (values.empty()) {
                return true;
            }
            if (values.size() != count) {
                return false;
            }
            for (const auto& uv : values) {
                if (!std::isfinite(uv.x) || !std::isfinite(uv.y)) {
                    return false;
                }
            }
            return true;
        };
        return valid(vertices_, vertices) && valid(corners_, corners);
    }
};

}

#endif
