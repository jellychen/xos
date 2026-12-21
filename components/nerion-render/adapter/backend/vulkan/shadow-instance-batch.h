/**
 * @file shadow-instance-batch.h
 * @brief One native draw into a light-facing tile of a Vulkan shadow atlas.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_SHADOW_INSTANCE_BATCH_H
#define NXR_RENDER_ADAPTER_VULKAN_SHADOW_INSTANCE_BATCH_H

#include <array>
#include <cstddef>
#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Address packed caster transforms and positional influences in the slot's pose buffer.
 */
struct VulkanShadowInstanceBatch {
    /**
     * @brief Half-open caster interval handled by all batches with this same starting caster.
     */
    std::size_t first_caster_{};
    std::size_t end_caster_{};

    /**
     * @brief Draw supplying geometry delta bindings, or the rigid sentinel from the slot.
     */
    std::size_t pose_source_{};

    /**
     * @brief Sixteen-byte vector offsets to the placement and influence arrays.
     */
    std::array<std::uint32_t, 2> offsets_{};

    /**
     * @brief Atlas face and number of placements in this command.
     */
    unsigned      face_{};
    std::uint32_t count_{};
};

}  // namespace XOS::Nerion::Detail
#endif
