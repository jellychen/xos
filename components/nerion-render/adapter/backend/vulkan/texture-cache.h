/**
 * @file texture-cache.h
 * @brief Vulkan texture residency, sampling and queued transfer preparation.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_TEXTURE_CACHE_H
#define NXR_RENDER_ADAPTER_VULKAN_TEXTURE_CACHE_H

#include "../../material-data-cache.h"

#include "../../frame.h"
#include "texture-frame.h"

#include <map>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Upload immutable material textures once and share native samplers by sampling state.
 */
class VulkanTextureCache final {
public:

    /**
     * @brief Borrow the initialized Vulkan device and its graphics queue.
     */
    explicit VulkanTextureCache(const VulkanContext& context) noexcept : context_(context) {
    }

    /**
     * @brief Release cached samplers after all frame-slot resources have been retired.
     */
    ~VulkanTextureCache();

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanTextureCache(const VulkanTextureCache&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanTextureCache& operator=(const VulkanTextureCache&) = delete;

    /**
     * @brief Pack new pixels and retain bindings for materials and an optional post-process input.
     * @param plan Frame draws whose texture inputs must be retained.
     * @param frame Fenced texture bindings and staging storage.
     * @param targets Frame-slot attachments borrowed for rendered material cubes.
     * @param basic Descriptor layout for unlit material textures.
     * @param lit Descriptor layout for lit material textures.
     * @param postTexture Immutable post-process input retained with the material images.
     * @return View of the additional input or VK_NULL_HANDLE when the frame has none.
     */
    [[nodiscard]] VkImageView Prepare(
        const Frame&                                        plan,
        VulkanTextureFrame&                                 frame,
        std::span<const std::shared_ptr<VulkanSceneTarget>> targets,
        VkDescriptorSetLayout                               basic,
        VkDescriptorSetLayout                               lit,
        const std::shared_ptr<const Texture>&               postTexture);

    /**
     * @brief Record copies and mip generation ahead of scene rendering on the graphics queue.
     */
    void EncodeUploads(VkCommandBuffer commands, const VulkanTextureFrame& frame) const;

    /**
     * @brief Publish uploaded images after command submission succeeds.
     */
    void CommitUploads(VulkanTextureFrame& frame) const noexcept;

private:

    /**
     * @brief Return or allocate the immutable device-local image for a live texture.
     */
    [[nodiscard]] const std::shared_ptr<VulkanMaterialTexture>& Get(
        const std::shared_ptr<const Texture>& texture);

    /**
     * @brief Reuse or allocate the native volume for a live grading table.
     */
    [[nodiscard]] const std::shared_ptr<VulkanMaterialTexture>& GetLookup(
        const std::shared_ptr<const ColorLut>& lookup);

    /**
     * @brief Reuse a Vulkan sampler for an identical filter and wrap description.
     */
    [[nodiscard]] VkSampler Sampler(const TextureSampling& settings);

    /**
     * @brief Allocate or reuse the image descriptor pool for this frame slot.
     */
    void PrepareDescriptors(
        VulkanTextureFrame&   frame,
        VkDescriptorSetLayout basic,
        VkDescriptorSetLayout lit) const;

    /**
     * @brief Parent device, kept alive by the rendering backend.
     */
    const VulkanContext& context_;

    /**
     * @brief Keep GPU images resident while CPU texture objects remain in use.
     */
    std::
        map<std::weak_ptr<const Texture>, std::shared_ptr<VulkanMaterialTexture>, std::owner_less<>>
            images_;

    /**
     * @brief Keep grading volumes resident while an effect holds their CPU owners.
     */
    std::map<
        std::weak_ptr<const ColorLut>,
        std::shared_ptr<VulkanMaterialTexture>,
        std::owner_less<>>
        lookups_;

    /**
     * @brief Native samplers shared across all images with the same sampling state.
     */
    std::map<TextureSampling, VkSampler> samplers_;

    /**
     * @brief Native or packed PBR extension image selected for the BRDF binding.
     */
    MaterialDataCache material_data_;
};

}  // namespace XOS::Nerion::Detail
#endif
