/**
 * @file cube-level.cc
 * @brief Allocate linear cubemap levels and populate their seam padding.
 */

#include "cube-level.h"

#include <cstddef>

namespace XOS::Nerion::Detail {

/**
 * @brief Allocate all six cube faces, including padding.
 * @param size Interior face extent in texels.
 */
CubeLevel::CubeLevel(int size)
    : size_(size), pixels_(static_cast<std::size_t>(6) * (size + 2) * (size + 2)) {
}

/**
 * @brief Add one texel of real neighboring radiance along every face edge.
 */
void CubeLevel::FillGutters() {
    FillCubeGutters(
        size_,
        [this](int face, int x, int y) { return At(face, x, y); },
        [this](int face, int x, int y, const glm::vec3& color) { At(face, x, y) = color; });
}

}  // namespace XOS::Nerion::Detail
