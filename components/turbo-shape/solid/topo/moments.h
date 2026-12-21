/**
 * @file moments.h
 * @brief Converts a central second moment matrix to physical rotational inertia.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_MOMENTS_H
#define TS_SOLID_TOPO_MOMENTS_H

#include <cmath>
#include <optional>
#include <glm/mat3x3.hpp>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Adds only the two transverse squares to preserve accuracy for thin parts.
 * @param moments Symmetric integral of the outer product of centroid-relative positions.
 * @return Symmetric inertia with negated mixed moments, empty for a nonfinite result.
 */
[[nodiscard]] inline std::optional<glm::dmat3> InertiaTensor(const glm::dmat3& moments) noexcept {
    glm::dmat3 tensor(0.);
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        tensor[i][i] = moments[j][j] + moments[k][k];
        tensor[j][i] = tensor[i][j] = -moments[i][j];
        if (!(tensor[i][i] > 0. && std::isfinite(tensor[i][i]) && std::isfinite(tensor[i][j]))) {
            return {};
        }
    }
    return tensor;
}
}

}

#endif
