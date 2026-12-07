/**
 * @file lit-frame.h
 * @brief Forward-shading uniform storage protected by a frame-slot fence.
 */

#ifndef NXR_ADAPTER_VULKAN_LIT_FRAME_H
#define NXR_ADAPTER_VULKAN_LIT_FRAME_H

#include "buffer.h"
#include "../../frame.h"

namespace XOS::Nerion::Detail {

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
     * @brief Upload one light block per SceneView and one material block per lit draw.
     */
    void Prepare(const Frame& frame, VkDescriptorSetLayout layout);

    /**
     * @brief Bind the draw and view offsets while retaining the same buffer descriptor set.
     */
    void Bind(
        VkCommandBuffer  commands,
        VkPipelineLayout layout,
        std::size_t      draw,
        std::size_t      lighting,
        bool             instanced = false) const noexcept;

    /**
     * @brief Bind a View block to an unlit pipeline. Its unused material offset is zero.
     * @param commands Recording command buffer.
     * @param layout Layout compatible with the shared View binding.
     * @param lighting Index of the View in the frame.
     */
    void BindView(
        VkCommandBuffer commands, VkPipelineLayout layout, std::size_t lighting) const noexcept;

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
     * @brief Native storage guarded by the slot's fence, including between windowed submissions.
     */
    std::unique_ptr<VulkanBuffer> buffer_;

    /**
     * @brief Offset for each lit packet within the buffer.
     */
    std::vector<std::uint32_t> offsets_;

    /**
     * @brief Shared material offsets whose RGB is provided by each native instance instead.
     */
    std::vector<std::uint32_t> instance_offsets_;

    /**
     * @brief The two dynamic bindings point into the same reusable buffer.
     */
    VkDescriptorPool pool_{VK_NULL_HANDLE};
    VkDescriptorSet  descriptor_{VK_NULL_HANDLE};
};

}  // namespace XOS::Nerion::Detail

#endif
