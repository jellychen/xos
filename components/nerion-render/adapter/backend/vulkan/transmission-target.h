/**
 * @file transmission-target.h
 * @brief Device-local opaque View capture with a preallocated sampling descriptor.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_TRANSMISSION_TARGET_H
#define NXR_RENDER_ADAPTER_VULKAN_TRANSMISSION_TARGET_H

#include "image.h"
#include "../../pixel-rect.h"

#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Reusable opaque radiance image for the transmissive section of a View.
 */
class VulkanTransmissionTarget final {
public:

    /**
     * @brief Allocate a mipmapped capture and bind it through the scene's immutable sampler.
     * @param context Device that owns the image and descriptor.
     * @param size Extent of the copy in pixels.
     * @param format Native format of the opaque View color.
     * @param layout Forward pipeline layout binding the backdrop.
     */
    VulkanTransmissionTarget(
        const VulkanContext&  context,
        PixelSize             size,
        VkFormat              format,
        VkDescriptorSetLayout layout);

    /**
     * @brief Bind the complete auxiliary opaque image without allocating a copy.
     * @param context Device that owns the descriptor.
     * @param source Mip-capable render target whose lifetime covers this binding.
     * @param format Native format of the borrowed color.
     * @param layout Forward pipeline layout binding the backdrop.
     */
    VulkanTransmissionTarget(
        const VulkanContext&  context,
        const VulkanImage&    source,
        VkFormat              format,
        VkDescriptorSetLayout layout);

    /**
     * @brief Drop the descriptor pool before destroying its sampled image.
     */
    ~VulkanTransmissionTarget();

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanTransmissionTarget(const VulkanTransmissionTarget&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanTransmissionTarget& operator=(const VulkanTransmissionTarget&) = delete;

    /**
     * @brief Record the clipped copy and mip chain. The source must be transfer-readable.
     * @param commands Command buffer for the backdrop transfer.
     * @param source Resolved opaque image in transfer-source layout with the capture's format.
     * @param clip Rectangle captured for the glass shader.
     * @param timingPool Optional timestamp pool for recording the copy/mip boundary.
     * @param copyEnd Reset query index at the end of the copy when timingPool is present.
     */
    void Capture(
        VkCommandBuffer    commands,
        const VulkanImage& source,
        PixelRect          clip,
        VkQueryPool        timingPool = VK_NULL_HANDLE,
        std::uint32_t      copyEnd    = 0) const;

    /**
     * @brief Fill a one-pixel backdrop with the View's premultiplied clear color.
     * @param commands Command buffer for the backdrop transfer.
     * @param color Premultiplied color in the target's linear encoding.
     */
    void Fill(VkCommandBuffer commands, const VkClearColorValue& color) const;

    /**
     * @brief Rebuild the derived levels and publish the borrowed opaque image.
     * @param commands Recording command buffer for the transfer and publication.
     * @pre Level zero is in color-attachment layout.
     */
    void FilterResolved(VkCommandBuffer commands) const;

    /**
     * @brief Compare the View's capture footprint and color format against the cached image.
     */
    [[nodiscard]] bool Matches(PixelSize size, VkFormat format) const noexcept {
        return image_.size_ == size && format_ == format;
    }

    /**
     * @brief Return the sampling descriptor for the transmissive draw section.
     */
    [[nodiscard]] VkDescriptorSet Descriptor() const noexcept {
        return descriptor_;
    }

    /**
     * @brief Borrow the captured color view when shadow bindings share its descriptor set.
     */
    [[nodiscard]] VkImageView View() const noexcept {
        return image_.view_;
    }

private:

    /**
     * @brief Allocate the binding once while the frame slot owns its entire backdrop.
     * @param layout Scene input layout used by the forward glass pipeline.
     */
    void BindImage(VkDescriptorSetLayout layout);

    /**
     * @brief Discard a previous capture after earlier shaders finish using it.
     * @param commands Command buffer for the backdrop transfer.
     */
    void BeginCapture(VkCommandBuffer commands) const;

    /**
     * @brief Device used for descriptor operations and format used for copy compatibility.
     */
    VkDevice device_;
    VkFormat format_;

    /**
     * @brief Writable capture for cropped or feedback-sensitive paths. Empty for a direct source.
     */
    std::optional<VulkanImage> owned_;

    /**
     * @brief Sampled image owned here or by the auxiliary scene target retaining this binding.
     */
    const VulkanImage& image_;

    /**
     * @brief Preallocated per-capture descriptor protected by the frame-slot fence.
     */
    VkDescriptorPool pool_{VK_NULL_HANDLE};
    VkDescriptorSet  descriptor_{VK_NULL_HANDLE};
};

}  // namespace XOS::Nerion::Detail

#endif
