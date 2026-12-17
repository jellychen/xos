/**
 * @file boundary.h
 * @brief Contiguous polygon loops shared by builders, immutable operands and result adapters.
 */

#ifndef TS_BOOLEAN_BOUNDARY_H
#define TS_BOOLEAN_BOUNDARY_H

#include <cstdint>
#include <span>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Stores one index per corner, including non-triangular input and output loops.
 */
struct Boundary {
    /**
     * @brief Point coordinates in model space.
     */
    std::vector<glm::dvec3> points_;

    /**
     * @brief Corner indices in polygon order.
     */
    std::vector<int> corners_;

    /**
     * @brief Offsets in storage order.
     */
    std::vector<std::uint32_t> offsets_{0};

    /**
     * @brief Reports the number of stored elements.
     * @return Number of stored elements.
     */
    [[nodiscard]] std::size_t Count() const noexcept {
        return offsets_.size() - 1;
    }

    /**
     * @brief Computes the loop result for boundary representation booleans.
     * @param face Face to process.
     * @return Computed value.
     */
    [[nodiscard]] std::span<const int> Loop(std::size_t face) const {
        return std::span(corners_).subspan(offsets_[face], offsets_[face + 1] - offsets_[face]);
    }

    /**
     * @brief Records the end of the current boundary in the corner buffer.
     */
    void CloseLoop();
};

}

#endif
