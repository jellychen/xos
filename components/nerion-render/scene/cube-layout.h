/**
 * @file cube-layout.h
 * @brief Face axes and pixel offsets shared by cube packing and radiance projection.
 */

#ifndef NXR_RENDER_SCENE_CUBE_LAYOUT_H
#define NXR_RENDER_SCENE_CUBE_LAYOUT_H

#include "../core/pixel-size.h"

#include <glm/vec3.hpp>

#include <algorithm>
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
 * @brief Count rows occupied by the preceding vertically stacked, padded cube bands.
 * @param base Interior extent of a face in the first band.
 * @param level Band index, or total band count when computing the atlas height.
 * @param minimum Smallest face extent allowed by the corresponding sampler.
 * @return First row of the requested band.
 */
[[nodiscard]] constexpr int StackedCubeBandTop(int base, int level, int minimum) noexcept {
    int top = 0;
    // Each band allocates two face rows, including a one-texel border on every face.
    for (int previous = 0; previous < level; ++previous) {
        top += kCubeRows * (std::max(base >> previous, minimum) + 2);
    }
    return top;
}

/**
 * @brief Compute the padded extent of the stacked capture source pyramid.
 * @param base Interior extent of a face in the first band.
 * @param levels Number of bands sampled by the lighting shader.
 * @param minimum Smallest allowed face extent.
 * @return Texture width and height in pixels.
 */
[[nodiscard]] constexpr PixelSize StackedCubeAtlasSize(int base, int levels, int minimum) noexcept {
    return {kCubeColumns * (base + 2), StackedCubeBandTop(base, levels, minimum)};
}

/**
 * @brief Locate the first row of an environment band in the folded atlas.
 * @param base Interior face size in the first band.
 * @param level Band index. Only the last band can repeat the minimum face size.
 * @return Top-down pixel offset, including the gutters of preceding bands.
 */
[[nodiscard]] constexpr int CompactCubeBandTop(int base, int level) noexcept {
    if (level == 0) {
        return 0;
    }
    const int lower = kCubeRows * (base + 2);
    // The second band starts the left column. Later bands follow a geometric size sum on the right.
    return level == 1 ? lower
                      : lower + kCubeRows * (base / 2 - 2 * (base >> level) + 2 * (level - 2));
}

/**
 * @brief Compute the allocation for the folded environment atlas sampled by scene materials.
 * @param base Interior face size in the first band.
 * @param last Final band index. The other bands halve in size with each level.
 * @param minimum Smallest face size allowed by the environment filter.
 * @return Width of the largest band and height of the tallest column including gutters.
 */
[[nodiscard]] constexpr PixelSize CompactCubeAtlasSize(int base, int last, int minimum) noexcept {
    const int leftEnd = CompactCubeBandTop(base, 1) + kCubeRows * (base / 2 + 2);
    const int rightEnd =
        CompactCubeBandTop(base, last) + kCubeRows * (std::max(base >> last, minimum) + 2);
    return {kCubeColumns * (base + 2), std::max(leftEnd, rightEnd)};
}

/**
 * @brief Address one RGBA texel in a folded cubemap, including its border.
 * @param base Width of an unpadded face at level zero.
 * @param level Band index in the packed roughness or sky chain.
 * @param face Cube face index in positive and negative axis order.
 * @param x Interior column or a one-texel gutter coordinate.
 * @param y Interior row or a one-texel gutter coordinate.
 * @return Channel offset from the start of the packed atlas.
 */
[[nodiscard]] constexpr std::size_t
CompactCubeOffset(int base, int level, int face, int x, int y) noexcept {
    const int tile = (base >> level) + 2;
    const int left = level < 2 ? 0 : kCubeColumns * (base / 2 + 2);
    const int u    = left + (face % kCubeColumns) * tile + x + 1;
    const int v    = CompactCubeBandTop(base, level) + (face / kCubeColumns) * tile + y + 1;
    return std::size_t(v * kCubeColumns * (base + 2) + u) * 4;
}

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
 * @brief Locate an RGBA texel in the padded 3 by 2 cube atlas.
 * @param stride Tile extent in texels, including a one-texel gutter at each edge.
 * @param face Index in cube-loader order.
 * @param x Source column, allowing -1 and stride - 2 for the two gutter columns.
 * @param y Source row, allowing -1 and stride - 2 for the two gutter rows.
 * @return Channel offset from the beginning of the atlas.
 */
[[nodiscard]] constexpr std::size_t
CubeAtlasOffset(int stride, unsigned face, int x, int y) noexcept {
    const int column = static_cast<int>(face % kCubeColumns) * stride + x + 1;
    const int row    = static_cast<int>(face / kCubeColumns) * stride + y + 1;
    return (static_cast<std::size_t>(row) * kCubeColumns * stride + column) * 4;
}

}  // namespace XOS::Nerion::Detail
#endif
