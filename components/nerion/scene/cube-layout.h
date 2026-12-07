/**
 * @file cube-layout.h
 * @brief Face axes and pixel offsets shared by cube packing and radiance projection.
 */

#ifndef NXR_SCENE_CUBE_LAYOUT_H
#define NXR_SCENE_CUBE_LAYOUT_H

#include <glm/vec3.hpp>

#include <array>
#include <cstddef>

namespace XOS::Nerion::Detail {

/**
 * @brief Number of padded tiles across the cube atlas.
 */
inline constexpr int kCubeColumns = 3;

/**
 * @brief Number of padded tiles down the cube atlas.
 */
inline constexpr int kCubeRows = 2;

/**
 * @brief Major axes in the loader's +X, -X, +Y, -Y, +Z, -Z face order.
 */
inline constexpr std::array<glm::vec3, 6> kCubeFaceAxes{
    {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}
};

/**
 * @brief Direction of increasing source column on each face.
 */
inline constexpr std::array<glm::vec3, 6> kCubeColumnAxes{
    {{0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {-1, 0, 0}}
};

/**
 * @brief Direction of increasing top-down source row on each face.
 */
inline constexpr std::array<glm::vec3, 6> kCubeRowAxes{
    {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}}
};

/**
 * @brief Locate an RGBA8 texel in the padded 3 by 2 cube atlas.
 * @param stride Tile extent in texels, including a one-texel gutter at each edge.
 * @param face Index in cube-loader order.
 * @param x Source column, allowing -1 and stride - 2 for the two gutter columns.
 * @param y Source row, allowing -1 and stride - 2 for the two gutter rows.
 * @return Byte offset from the beginning of the atlas.
 */
[[nodiscard]] constexpr std::size_t CubeAtlasOffset(int stride, unsigned face, int x, int y)
    noexcept {
    const int column = static_cast<int>(face % kCubeColumns) * stride + x + 1;
    const int row    = static_cast<int>(face / kCubeColumns) * stride + y + 1;
    return (static_cast<std::size_t>(row) * kCubeColumns * stride + column) * 4;
}

}  // namespace XOS::Nerion::Detail
#endif
