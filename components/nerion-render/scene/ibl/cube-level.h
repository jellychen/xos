/**
 * @file cube-level.h
 * @brief Seam-aware CPU storage for one linear environment cubemap level.
 */

#ifndef NXR_RENDER_SCENE_IBL_CUBE_LEVEL_H
#define NXR_RENDER_SCENE_IBL_CUBE_LEVEL_H

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Identifies a cubemap face and the top-down coordinates within it.
 */
struct CubeLocation {
    /**
     * @brief Face index in +X, -X, +Y, -Y, +Z, -Z order.
     */
    int face_;

    /**
     * @brief Normalized coordinates within the face, with v increasing downwards.
     */
    glm::vec2 uv_;
};

/**
 * @brief Store one environment mip in six faces with one gutter texel on each side.
 * @details Fill the interior texels and call FillGutters() once before filtering this level.
 */
class CubeLevel final {
public:

    /**
     * @brief Allocate one linear RGB cube mip.
     * @param size Width and height of each face, excluding its gutters.
     */
    explicit CubeLevel(int size);

    /**
     * @brief Return the logical face width without its gutters.
     * @return Face extent in texels.
     */
    [[nodiscard]] int Size() const noexcept {
        return size_;
    }

    /**
     * @brief Access an interior or gutter texel for writing.
     * @param face Face index in the standard cube order.
     * @param x Horizontal texel index from -1 to Size().
     * @param y Vertical texel index from -1 to Size().
     * @return Writable linear RGB radiance.
     */
    [[nodiscard]] glm::vec3& At(int face, int x, int y) noexcept;

    /**
     * @brief Read an interior or gutter texel.
     * @param face Face index in the standard cube order.
     * @param x Horizontal texel index from -1 to Size().
     * @param y Vertical texel index from -1 to Size().
     * @return Borrowed linear RGB radiance.
     */
    [[nodiscard]] const glm::vec3& At(int face, int x, int y) const noexcept;

    /**
     * @brief Copy the neighboring face texels into the gutters used by bilinear filtering.
     */
    void FillGutters();

    /**
     * @brief Filter one mip at a previously projected direction.
     * @param location Face and normalized direction to sample.
     * @return Bilinearly filtered linear RGB radiance.
     */
    [[nodiscard]] glm::vec3 Sample(const CubeLocation& location) const noexcept;

private:

    /**
     * @brief Face width or height without padding.
     */
    int size_;

    /**
     * @brief Six contiguous, row-major faces including their gutters.
     */
    std::vector<glm::vec3> pixels_;
};

/**
 * @brief Select the major face and project a world-space direction.
 * @param ray Nonzero direction, not necessarily normalized.
 * @return Face index and top-down coordinates.
 */
[[nodiscard]] CubeLocation ProjectCube(const glm::vec3& ray) noexcept;

/**
 * @brief Unproject a normalized face coordinate to an unnormalized world-space direction.
 * @param face Face index in the standard cube order.
 * @param uv Top-down face coordinates, which may extend beyond the edge for gutters.
 * @return Direction with a unit component along the face's major axis.
 */
[[nodiscard]] glm::vec3 CubeDirection(int face, const glm::vec2& uv) noexcept;

/**
 * @brief Populate a cubemap's bilinear padding without requiring its storage to be RGB32F.
 * @param size Interior width of a face, in texels.
 * @param read Read linear RGB from a previously populated texel.
 * @param write Store a radiance value in one gutter texel.
 */
template <class Read, class Write>
void FillCubeGutters(int size, const Read& read, const Write& write) {
    // Reproject each border center onto its neighbor to preserve orientation across edges.
    const auto copyNeighbor = [&](int face, int x, int y) {
        const auto       uv       = (glm::vec2{x, y} + 0.5f) / static_cast<float>(size);
        const auto       neighbor = ProjectCube(CubeDirection(face, uv));
        const glm::ivec2 pixel{neighbor.uv_ * static_cast<float>(size)};
        write(
            face,
            x,
            y,
            read(
                neighbor.face_,
                std::clamp(pixel.x, 0, size - 1),
                std::clamp(pixel.y, 0, size - 1)));
    };
    for (int face = 0; face < 6; ++face) {
        for (int i = 0; i < size; ++i) {
            copyNeighbor(face, i, -1);
            copyNeighbor(face, i, size);
            copyNeighbor(face, -1, i);
            copyNeighbor(face, size, i);
        }
        // Each corner substitutes the average of the three incident face texels.
        for (int y : {-1, size}) {
            for (int x : {-1, size}) {
                const int innerX = std::clamp(x, 0, size - 1);
                const int innerY = std::clamp(y, 0, size - 1);
                write(
                    face,
                    x,
                    y,
                    (read(face, x, innerY) + read(face, innerX, y) + read(face, innerX, innerY)) /
                        3.0f);
            }
        }
    }
}

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_SCENE_IBL_CUBE_LEVEL_H
