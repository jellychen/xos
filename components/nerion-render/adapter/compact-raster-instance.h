/**
 * @file compact-raster-instance.h
 * @brief Shared-basis vertex input for compatible triangle instance runs.
 */

#ifndef NXR_RENDER_ADAPTER_COMPACT_RASTER_INSTANCE_H
#define NXR_RENDER_ADAPTER_COMPACT_RASTER_INSTANCE_H

#include "raster-instance.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Lowest placement count worth preparing a shared basis for the vertex shader.
 */
inline constexpr std::size_t kCompactInstanceThreshold = 8;

/**
 * @brief Shared clip and model bases followed by the normal matrix and facing sign.
 */
using RasterInstanceBasis = std::array<glm::vec4, 10>;

/**
 * @brief The three columns that can vary between placements with certified common bases.
 */
struct CompactRasterInstance {
    /**
     * @brief Fourth column of the centered local-to-clip matrix.
     */
    glm::vec4 clip_origin_;

    /**
     * @brief World-space origin, with the first Morph record bit-packed in W.
     * @details The shader restores the affine W of one before building the model matrix.
     */
    glm::vec4 model_origin_;

    /**
     * @brief Linear RGB multiplied by the placement's color, with Morph count in W.
     * @details Opacity remains in the material, so the shader restores a tint alpha of one.
     */
    glm::vec4 tint_;
};

static_assert(sizeof(CompactRasterInstance) == 3 * sizeof(glm::vec4));

/**
 * @brief Verify that placements share matrix bases and use affine model origins.
 * @param placements Consecutive compatible draws accepted by the raster batch planner.
 * @pre The batch contains at least one placement.
 * @return True when the first placement can supply every clip, model and normal basis.
 */
[[nodiscard]] inline bool HasCompactInstanceBasis(std::span<const Draw> placements) noexcept {
    const auto& first = placements.front();
    for (std::size_t index = 0; index < placements.size();) {
        const auto& draw = placements[index];
        // Culling can split one mesh into certified ranges or leave individual packets.
        // Compare the first packet of a range before skipping its verified continuation.
        if (draw.model_[3].w != 1 ||
            (index != 0 && (!SameMatrixBasis(draw.model_, first.model_) ||
                            !SameMatrixBasis(draw.transform_, first.transform_)))) {
            return false;
        }
        index += RigidInstanceAdvance(draw, placements.size() - index);
    }
    return true;
}

/**
 * @brief Extract the exact columns shared by the placements in a certified batch.
 * @param draw Any packet from that common-basis run.
 * @return Shader records in clip, model, normal order.
 */
[[nodiscard]] inline RasterInstanceBasis MakeRasterInstanceBasis(const Draw& draw) noexcept {
    const auto normal = RasterNormalMatrix(draw.model_);
    return {
        draw.transform_[0],
        draw.transform_[1],
        draw.transform_[2],
        draw.model_[0],
        draw.model_[1],
        draw.model_[2],
        normal[0],
        normal[1],
        normal[2],
        normal[3]};
}

/**
 * @brief Pack one native placement without repeating its shared bases.
 * @param draw Immutable placement whose matrices agree with the batch basis.
 * @param morphFirst First active record in the backend's bound influence storage.
 * @return Exact origins and RGB with the packed offset and count for this pose.
 */
[[nodiscard]] inline CompactRasterInstance PackCompactRasterInstance(
    const Draw&   draw,
    std::uint32_t morphFirst = 0) noexcept {
    const auto rgb   = draw.MaterialColor();
    const auto count = static_cast<std::uint32_t>(draw.Morph().size());
    return {
        draw.transform_[3],
        {glm::vec3{draw.model_[3]}, std::bit_cast<float>(count ? morphFirst : 0u)},
        {rgb.r_, rgb.g_, rgb.b_, std::bit_cast<float>(count)}
    };
}

/**
 * @brief Write compact placement slots, preserving unchanged vectors in a resident prefix.
 * @param draws Batch verified by HasCompactInstanceBasis().
 * @param records Writable storage for exactly one compact record per draw.
 * @param morph Destination for the batch's independently addressed influences.
 * @param initialized Number of previously uploaded slots in the destination prefix.
 * @return Active influences and bytes changed in the placement stream.
 */
[[nodiscard]] RasterInstanceUpload PackCompactRasterInstanceBatch(
    std::span<const Draw> draws,
    std::span<std::byte>  records,
    std::span<glm::uvec4> morph,
    std::size_t           initialized);

/**
 * @brief Pack compact records as rows with separate clip and attribute bands.
 * @param draws Batch verified by HasCompactInstanceBasis().
 * @param rows Writable storage for complete rows, including unused padding at the end.
 * @param morph Destination for the batch's independently addressed influences.
 * @param rowWidth Nonzero power-of-two count of placements per row.
 * @param initialized Count of occupied slots with previously uploaded contents.
 * @return Active influences and clip and attribute dirty intervals in draw order.
 */
[[nodiscard]] RasterInstanceUpload PackCompactRasterInstanceRows(
    std::span<const Draw> draws,
    std::span<std::byte>  rows,
    std::span<glm::uvec4> morph,
    std::size_t           rowWidth,
    std::size_t           initialized);

}  // namespace XOS::Nerion::Detail
#endif
