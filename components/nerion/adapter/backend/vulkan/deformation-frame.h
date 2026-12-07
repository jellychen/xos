/**
 * @file deformation-frame.h
 * @brief Reuses native Vulkan pose data and descriptors behind a frame-slot fence.
 */

#ifndef NXR_ADAPTER_VULKAN_DEFORMATION_FRAME_H
#define NXR_ADAPTER_VULKAN_DEFORMATION_FRAME_H

#include "../../draw.h"
#include "deformed-draw.h"

#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Own the per-slot storage buffer and bindings for one or more deformed meshes.
 */
class VulkanDeformationFrame final {
public:

    /**
     * @brief Retain the existing device and storage buffer capacity.
     */
    explicit VulkanDeformationFrame(const VulkanContext& context);

    /**
     * @brief Release the pool and pose after the slot's GPU commands complete.
     */
    ~VulkanDeformationFrame();

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanDeformationFrame(const VulkanDeformationFrame&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanDeformationFrame& operator=(const VulkanDeformationFrame&) = delete;

    /**
     * @brief Reset the batch and grow its mapped pose buffer or descriptor pool if needed.
     */
    void Prepare(std::span<const Draw> draws, VkDescriptorSetLayout layout);

    /**
     * @brief Append the palette and active morphs and retain their immutable attribute streams.
     */
    void Set(
        std::size_t                          index,
        const Draw&                          draw,
        const std::shared_ptr<VulkanBuffer>& streams,
        std::uint32_t                        skinOffset);

    /**
     * @brief Return the descriptor and offsets when the draw uses deformation.
     */
    [[nodiscard]] const VulkanDeformedDraw* At(std::size_t index) const noexcept {
        return draws_.empty() || !draws_[index].descriptor_ ? nullptr : &draws_[index];
    }

    /**
     * @brief Borrow the common descriptor for all staged rigid placements in this slot.
     * @return Native binding, or null when no compatible batch was stored.
     */
    [[nodiscard]] VkDescriptorSet Instances() const noexcept { return instances_; }

    /**
     * @brief Read the vector offset of a placement in the frame's storage buffer.
     * @param index Draw index in a prepared compatible batch.
     * @return Starting offset in sixteen-byte vectors.
     */
    [[nodiscard]] std::uint32_t InstanceOffset(std::size_t index) const noexcept {
        return instance_offsets_[index];
    }

private:

    /**
     * @brief Parent queue device.
     */
    const VulkanContext& context_;

    /**
     * @brief Maximum range exposed by a storage buffer descriptor.
     */
    std::size_t max_storage_{};

    /**
     * @brief Storage binding alignment for a point draw's subrange of the shared pose buffer.
     */
    std::size_t point_pose_alignment_{};

    /**
     * @brief Pool owning descriptors for the reusable frame slot.
     */
    VkDescriptorPool pool_{};

    /**
     * @brief Number of active descriptors supported without pool growth.
     */
    std::uint32_t capacity_{};

    /**
     * @brief Host-coherent storage for pose data followed by rigid raster instances.
     */
    std::unique_ptr<VulkanBuffer> pose_;

    /**
     * @brief Number of bytes written into the mapped buffer for the current frame.
     */
    std::size_t written_{};

    /**
     * @brief Per-draw retained bindings in the order scheduled by the compositor.
     */
    std::vector<VulkanDeformedDraw> draws_;

    /**
     * @brief Storage-buffer descriptor and vector offsets for all rigid placements in the slot.
     */
    VkDescriptorSet instances_{};
    std::vector<std::uint32_t> instance_offsets_;
};

}  // namespace XOS::Nerion::Detail
#endif
