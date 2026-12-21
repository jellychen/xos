/**
 * @file volume-draw.h
 * @brief Immutable scalar-field submission shared by the camera passes of a frame.
 */

#ifndef NXR_RENDER_ADAPTER_VOLUME_DRAW_H
#define NXR_RENDER_ADAPTER_VOLUME_DRAW_H

#include "../core/matrix.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace XOS::Nerion {

class Volume;
class Geometry;

namespace Detail {

/**
 * @brief Keep voxel storage alive independently of the node that authored this packet.
 */
struct VolumeDraw {
    /**
     * @brief Capture supported opaque grids once per edit. Null selects point projection.
     */
    [[nodiscard]] static std::shared_ptr<const VolumeDraw> Prepare(
        const Volume& volume,
        int           maxExtent = 2048);

    /**
     * @brief One procedural point dispatches the entire batch without a per-pixel vertex list.
     */
    [[nodiscard]] static const std::shared_ptr<const Geometry>& Proxy();

    /**
     * @brief Check for lossless normalized-byte storage before the first GPU upload.
     * @return Packed values or an empty vector when float precision is required.
     */
    [[nodiscard]] std::vector<std::uint8_t> PackSamples() const;

    /**
     * @brief X-fastest samples retain the same allocation across transfer and placement edits.
     */
    std::shared_ptr<const std::vector<float>> samples_;

    /**
     * @brief Normalized grid to node and its inverse, interleaved for each affine placement.
     */
    std::vector<Matrix> transforms_;

    /**
     * @brief Linear color transfer levels, padded to four channels for texture upload.
     */
    std::vector<std::vector<glm::vec4>> colors_;

    /**
     * @brief Grid size, physical extent and normalized texel offset.
     */
    glm::ivec3 size_;
    glm::vec3  span_;
    glm::vec3  offset_;

    /**
     * @brief Scalar cutoff and low/high transfer endpoints.
     */
    glm::vec3 range_;

    /**
     * @brief Classification mode, sample count, linear filtering and crossing refinement.
     */
    glm::uvec4 settings_;
};

}  // namespace Detail
}  // namespace XOS::Nerion

#endif
