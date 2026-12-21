/**
 * @file volume-cache.h
 * @brief Device-local Vulkan grid storage and view-specific descriptors.
 */

#ifndef NXR_RENDER_VULKAN_VOLUME_CACHE_H
#define NXR_RENDER_VULKAN_VOLUME_CACHE_H

#include "volume-frame.h"

#include <map>

namespace XOS::Nerion::Detail {

/**
 * @brief Cache immutable uploads while the source is live. Frame slots own in-flight references.
 */
class VulkanVolumeCache final {
public:

    /**
     * @brief Validate all candidate devices before surface selection without picking a queue.
     * @param context Owned instance or borrowed physical device.
     * @return Common supported grid extent, or zero to use portable projection.
     */
    static int MaxExtent(const VulkanContext& context) noexcept;

    /**
     * @brief Create shader bindings lazily on the first scalar draw.
     * @param context Graphics device.
     * @param texture Existing material layout reserved for set one.
     * @param lighting Existing camera and clipping layout for set two.
     */
    VulkanVolumeCache(
        const VulkanContext&  context,
        VkDescriptorSetLayout texture,
        VkDescriptorSetLayout lighting);

    /**
     * @brief Release layouts and samplers after the device is idle.
     */
    ~VulkanVolumeCache();

    VulkanVolumeCache(const VulkanVolumeCache&)            = delete;
    VulkanVolumeCache& operator=(const VulkanVolumeCache&) = delete;

    /**
     * @brief Drop expired resources before recording a new submission.
     */
    void Collect();

    /**
     * @brief Stage immutable resources before beginning the render pass.
     * @param commands Primary buffer receiving image copies.
     * @param frame Fence-protected staging owners.
     * @param packet Immutable scalar volume and placements.
     */
    void Upload(
        VkCommandBuffer                          commands,
        VulkanVolumeFrame&                       frame,
        const std::shared_ptr<const VolumeDraw>& packet);

    /**
     * @brief Bind a per-view camera and draw conservative instanced screen strips.
     * @param commands Active graphics command buffer.
     * @param frame Slot data for this submission.
     * @param packet Immutable volume captured by the planner.
     * @param clip Node-to-clip transform with jitter.
     * @param size Physical target dimensions.
     */
    void Draw(
        VkCommandBuffer                          commands,
        VulkanVolumeFrame&                       frame,
        const std::shared_ptr<const VolumeDraw>& packet,
        const Matrix&                            clip,
        PixelSize                                size);

    /**
     * @brief Graphics layout used with the existing scene lighting descriptor set.
     */
    VkPipelineLayout layout_{};

private:

    /**
     * @brief Parent device, private resource layout and nearest/linear samplers.
     */
    const VulkanContext&  context_;
    VkDescriptorSetLayout bindings_{};
    VkSampler             samplers_[2]{};

    /**
     * @brief Grid identity survives edits to color or instance placement.
     */
    std::map<
        std::weak_ptr<const std::vector<float>>,
        std::shared_ptr<VulkanVolumeTexture>,
        std::owner_less<void>>
        fields_;
    std::map<
        std::weak_ptr<const VolumeDraw>,
        std::shared_ptr<VulkanVolumeTexture>,
        std::owner_less<void>>
        ramps_;
    std::map<std::weak_ptr<const VolumeDraw>, std::shared_ptr<VulkanBuffer>, std::owner_less<void>>
        placements_;

    /**
     * @brief Release partial native allocations on failure or normal destruction.
     */
    void Reset() noexcept;
};

}  // namespace XOS::Nerion::Detail
#endif
