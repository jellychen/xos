/**
 * @file planar-frame.h
 * @brief Bind reflected color attachments to the Vulkan textured-mesh layout.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_PLANAR_FRAME_H
#define NXR_RENDER_ADAPTER_VULKAN_PLANAR_FRAME_H

#include <vulkan/vulkan.h>

#include <memory>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

struct Frame;
class VulkanSceneTarget;

/**
 * @brief Retain one sampler and reusable descriptor storage protected by a frame-slot fence.
 */
class VulkanPlanarFrame final {
public:

    /**
     * @brief Create the sampler for projective reflection reads.
     * @param device Vulkan device which outlives this object.
     */
    explicit VulkanPlanarFrame(VkDevice device);

    /**
     * @brief Release native bindings after the frame-slot fence has completed.
     */
    ~VulkanPlanarFrame();

    VulkanPlanarFrame(const VulkanPlanarFrame&)            = delete;
    VulkanPlanarFrame& operator=(const VulkanPlanarFrame&) = delete;

    /**
     * @brief Bind each unique capture once after the slot's fence signals.
     * @param frame Frame containing mirror draws.
     * @param targets Prepared native color images indexed by the draw packets.
     * @param layout Descriptor layout for an unlit mesh texture.
     * @param depthLayout Layout including the reflected depth map for blended receivers.
     */
    void Prepare(
        const Frame&                                        frame,
        std::span<const std::shared_ptr<VulkanSceneTarget>> targets,
        VkDescriptorSetLayout                               layout,
        VkDescriptorSetLayout                               depthLayout);

    /**
     * @brief Borrow the texture descriptor for a referenced capture.
     * @param target Frame attachment index in this submission.
     * @return Descriptor valid until this frame slot is reused.
     */
    [[nodiscard]] VkDescriptorSet At(unsigned target) const noexcept {
        return sets_[target];
    }

private:

    /**
     * @brief Native owner of the reflected-image descriptors and sampler.
     */
    VkDevice         device_;
    VkSampler        sampler_{};
    VkSampler        depth_sampler_{};
    VkDescriptorPool pool_{};

    /**
     * @brief Number of reflected color descriptors supported by the current pool.
     */
    unsigned capacity_{};

    /**
     * @brief Sparse lookup table indexed by frame attachment index.
     */
    std::vector<VkDescriptorSet> sets_;

    /**
     * @brief Native sets and their layouts, retained until the capture topology changes.
     */
    std::vector<VkDescriptorSet>       descriptors_;
    std::vector<VkDescriptorSetLayout> layouts_;

    /**
     * @brief Temporary capture indices and required layouts for the current submission.
     */
    std::vector<unsigned>              captures_;
    std::vector<VkDescriptorSetLayout> required_layouts_;

    /**
     * @brief Attachment contents and writes staged for one driver call on the fenced slot.
     */
    std::vector<VkDescriptorImageInfo> image_infos_;
    std::vector<VkWriteDescriptorSet>  writes_;
};

}  // namespace XOS::Nerion::Detail
#endif
