/**
 * @file cube-level.cc
 * @brief Cube face projection, edge padding, and bilinear sampling.
 */

#include "cube-level.h"

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::Detail {

/**
 * @brief Allocate all six cube faces, including padding.
 * @param size Interior face extent in texels.
 */
CubeLevel::CubeLevel(int size)
    : size_(size), pixels_(static_cast<std::size_t>(6) * (size + 2) * (size + 2)) {
}

/**
 * @brief Borrow a mutable texel in one padded cube face.
 * @param face Face index.
 * @param x Horizontal texel index from -1 to Size().
 * @param y Vertical texel index from -1 to Size().
 * @return Writable linear radiance.
 */
glm::vec3& CubeLevel::At(int face, int x, int y) noexcept {
    const auto stride = static_cast<std::size_t>(size_ + 2);
    return pixels_[(face * stride + (y + 1)) * stride + (x + 1)];
}

/**
 * @brief Borrow a texel in one padded cube face.
 * @param face Face index.
 * @param x Horizontal texel index from -1 to Size().
 * @param y Vertical texel index from -1 to Size().
 * @return Linear radiance owned by this mip.
 */
const glm::vec3& CubeLevel::At(int face, int x, int y) const noexcept {
    const auto stride = static_cast<std::size_t>(size_ + 2);
    return pixels_[(face * stride + (y + 1)) * stride + (x + 1)];
}

/**
 * @brief Map a direction to the face with the greatest projected component.
 * @param ray Nonzero world-space direction.
 * @return One face and its normalized top-down coordinates.
 */
CubeLocation ProjectCube(const glm::vec3& ray) noexcept {
    // These swizzles are the inverse of CubeDirection and the same as in the GPU lookup.
    const auto axes = glm::abs(ray);
    if (axes.x >= axes.y && axes.x >= axes.z) {
        const bool positive = ray.x >= 0;
        return {
            positive ? 0 : 1,
            glm::vec2{positive ? -ray.z : ray.z, -ray.y}
            * (0.5f / axes.x) + 0.5f
        };
    }
    if (axes.y >= axes.z) {
        const bool positive = ray.y >= 0;
        return {
            positive ? 2 : 3, glm::vec2{ray.x, positive ? ray.z : -ray.z}
                 * (0.5f / axes.y) + 0.5f
        };
    }
    const bool positive = ray.z >= 0;
    return {
        positive ? 4 : 5, glm::vec2{positive ? ray.x : -ray.x, -ray.y}
             * (0.5f / axes.z) + 0.5f
    };
}

/**
 * @brief Compute the cube plane's direction for a normalized face coordinate.
 * @param face Face index in +X, -X, +Y, -Y, +Z, -Z order.
 * @param uv Top-down coordinate on the face.
 * @return Direction whose major component on the input face is plus or minus one.
 */
glm::vec3 CubeDirection(int face, const glm::vec2& uv) noexcept {
    // The face plane spans [-1, 1] along both tangent axes.
    const auto axes = 2.0f * uv - 1.0f;
    switch (face) {
    case 0:  return {1, -axes.y, -axes.x};
    case 1:  return {-1, -axes.y, axes.x};
    case 2:  return {axes.x, 1, axes.y};
    case 3:  return {axes.x, -1, -axes.y};
    case 4:  return {axes.x, -axes.y, 1};
    default: return {-axes.x, -axes.y, -1};
    }
}

/**
 * @brief Add one texel of real neighboring radiance along every face edge.
 */
void CubeLevel::FillGutters() {
    // Reproject the border texel center so the touching edge uses its neighbor's orientation.
    const auto copyNeighbor = [&](int face, int x, int y) {
        const auto       uv       = (glm::vec2{x, y} + 0.5f) / static_cast<float>(size_);
        const auto       neighbor = ProjectCube(CubeDirection(face, uv));
        const glm::ivec2 pixel{neighbor.uv_ * static_cast<float>(size_)};
        At(face, x, y) = At(
            neighbor.face_, std::clamp(pixel.x, 0, size_ - 1), std::clamp(pixel.y, 0, size_ - 1));
    };

    // Fill the four edges first. At each corner all three touching faces share one footprint.
    for (int face = 0; face < 6; ++face) {
        for (int i = 0; i < size_; ++i) {
            copyNeighbor(face, i, -1);
            copyNeighbor(face, i, size_);
            copyNeighbor(face, -1, i);
            copyNeighbor(face, size_, i);
        }
        for (int y : {-1, size_}) {
            for (int x : {-1, size_}) {
                const int innerX = std::clamp(x, 0, size_ - 1);
                const int innerY = std::clamp(y, 0, size_ - 1);
                At(face, x, y) =
                    (At(face, x, innerY) + At(face, innerX, y) + At(face, innerX, innerY)) / 3.0f;
            }
        }
    }
}

/**
 * @brief Sample one mip using the gutters to filter over cube face boundaries.
 * @param location Previously projected cube face and normalized coordinates.
 * @return Bilinear radiance in linear RGB.
 */
glm::vec3 CubeLevel::Sample(const CubeLocation& location) const noexcept {
    // Texel centers are at half-integer coordinates in the face's normalized domain.
    const auto pixel  = glm::clamp(location.uv_, 0.0f, 1.0f) * static_cast<float>(size_) - 0.5f;
    const auto base   = glm::floor(pixel);
    const auto weight = pixel - base;
    const glm::ivec2 cell{base};
    const auto       face = location.face_;
    const auto upper = glm::mix(At(face, cell.x, cell.y), At(face, cell.x + 1, cell.y), weight.x);
    const auto lower =
        glm::mix(At(face, cell.x, cell.y + 1), At(face, cell.x + 1, cell.y + 1), weight.x);
    return glm::mix(upper, lower, weight.y);
}

}  // namespace XOS::Nerion::Detail
