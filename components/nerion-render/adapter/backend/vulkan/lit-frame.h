/**
 * @file lit-frame.h
 * @brief Forward-shading uniform storage protected by a frame-slot fence.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_LIT_FRAME_H
#define NXR_RENDER_ADAPTER_VULKAN_LIT_FRAME_H

#include "buffer.h"
#include "../../frame.h"

#include <array>

namespace XOS::Nerion::Detail {

class VulkanDeformationFrame;

/**
 * @brief Reuse one mapped buffer and one descriptor for all lit draws in a frame slot.
 */
class VulkanLitFrame final {
public:

    /**
     * @brief Borrow the device and cache its required alignment for dynamic offsets.
     */
    explicit VulkanLitFrame(const VulkanContext& context);

    /**
     * @brief Release the slot's descriptor after its frame fence has finished.
     */
    ~VulkanLitFrame();

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanLitFrame(const VulkanLitFrame&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanLitFrame& operator=(const VulkanLitFrame&) = delete;

    /**
     * @brief Upload one light block per view and only the material blocks used by native commands.
     * @param frame Frame whose passes refer to lit material and view state.
     * @param layout Layout of the shader's forward uniform descriptor.
     * @param deformation Prepared placement storage, or null when all commands are individual.
     */
    void Prepare(
        const Frame&                  frame,
        VkDescriptorSetLayout         layout,
        const VulkanDeformationFrame* deformation);

    /**
     * @brief Bind the draw and view offsets while retaining the same buffer descriptor set.
     */
    void Bind(
        VkCommandBuffer  commands,
        VkPipelineLayout layout,
        std::size_t      draw,
        std::size_t      lighting,
        bool             instanced = false,
        unsigned         clipping  = 0) const noexcept;

    /**
     * @brief Bind a View block to an unlit pipeline. Its unused material offset is zero.
     * @param commands Recording command buffer.
     * @param layout Layout compatible with the shared View binding.
     * @param lighting Index of the View in the frame.
     * @param clipping Index of the projected local planes or zero.
     */
    void BindView(
        VkCommandBuffer  commands,
        VkPipelineLayout layout,
        std::size_t      lighting,
        unsigned         clipping = 0) const noexcept;

private:

    /**
     * @brief Device and host-visible memory provider borrowed for the lifetime of the slot.
     */
    const VulkanContext& context_;

    /**
     * @brief Alignment checked by the device for dynamic uniform offsets.
     */
    VkDeviceSize alignment_{};

    /**
     * @brief Byte spacing between consecutive view blocks.
     */
    VkDeviceSize lighting_stride_{};

    /**
     * @brief Aligned byte spacing and frame-local base of each clipping block.
     */
    VkDeviceSize clipping_stride_{};
    VkDeviceSize clipping_base_{};

    /**
     * @brief Native storage guarded by the slot's fence, including between windowed submissions.
     */
    std::unique_ptr<VulkanBuffer> buffer_;

    /**
     * @brief Complete previous material interval in this slot, as an inclusive start and exclusive
     * end.
     */
    std::array<VkDeviceSize, 2> material_range_{};

    /**
     * @brief Offset for each lit packet within the buffer.
     */
    std::vector<std::uint32_t> offsets_;

    /**
     * @brief Shared material offsets whose RGB is provided by each native instance instead.
     */
    std::vector<std::uint32_t> instance_offsets_;

    /**
     * @brief Per-packet usage bits for individual and instanced uniform blocks.
     */
    std::vector<std::uint8_t> material_use_;

    /**
     * @brief The dynamic bindings point into the same reusable buffer.
     */
    VkDescriptorPool pool_{VK_NULL_HANDLE};
    VkDescriptorSet  descriptor_{VK_NULL_HANDLE};
};

}  // namespace XOS::Nerion::Detail

#endif
