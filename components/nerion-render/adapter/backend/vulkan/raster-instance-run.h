/**
 * @file raster-instance-run.h
 * @brief A contiguous placement range staged for one Vulkan raster batch.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_RASTER_INSTANCE_RUN_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_RASTER_INSTANCE_RUN_H

#include "../../compact-raster-instance.h"

#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Describe an uploaded batch without allocating a lookup entry per placement.
 */
struct VulkanRasterInstanceRun {
    /**
     * @brief Inclusive first and exclusive last frame draw indices, in raster order.
     */
    std::size_t first_{};
    std::size_t end_{};

    /**
     * @brief Offset of the first placement, in sixteen-byte shader records.
     */
    std::uint32_t first_vector_{};

    /**
     * @brief Whether the batch stores a common basis immediately before compact placements.
     */
    bool compact_{};

    /**
     * @brief Optional prepared draw that supplies the common geometry's Morph deltas.
     */
    std::optional<std::size_t> morph_source_{};

    /**
     * @brief Address the first placement of a command, which may start inside this batch.
     * @param index Frame draw index within the uploaded range.
     * @return Native vector offset for the draw's push constants.
     */
    [[nodiscard]] std::uint32_t Offset(std::size_t index) const noexcept {
        const auto stride = compact_ ? sizeof(CompactRasterInstance) : sizeof(RasterInstance);
        return first_vector_ +
               static_cast<std::uint32_t>((index - first_) * (stride / sizeof(glm::uvec4)));
    }

    /**
     * @brief Encode the instance layout and shared basis location for the vertex shader.
     * @param hasMorphs Whether the instances read sparse Morph influences.
     * @return Flags and vector offset, leaving the top bit reserved for disabling fog.
     */
    [[nodiscard]] std::uint32_t ShaderFlags(bool hasMorphs) const noexcept {
        // The storage range is at most 32 bits in bytes, so a vector offset fits in 28 bits.
        constexpr auto kBasisVectors =
            static_cast<std::uint32_t>(sizeof(RasterInstanceBasis) / sizeof(glm::uvec4));
        const auto basis = compact_ ? ((first_vector_ - kBasisVectors) << 2) | 2u : 0u;
        return basis | std::uint32_t{hasMorphs};
    }
};

/**
 * @brief Find a candidate batch while advancing through ordered draws in one pass.
 * @param pending Sorted uploaded ranges. Each finished prefix is consumed once.
 * @param index Next ascending frame packet index.
 * @return Borrowed batch containing this packet, or null for an individual draw.
 */
[[nodiscard]] inline const VulkanRasterInstanceRun* FindRasterInstanceRun(
    std::span<const VulkanRasterInstanceRun>& pending,
    std::size_t                               index) noexcept {
    while (!pending.empty() && pending.front().end_ <= index) {
        pending = pending.subspan(1);
    }
    return !pending.empty() && pending.front().first_ <= index ? &pending.front() : nullptr;
}

}  // namespace XOS::Nerion::Detail
#endif
