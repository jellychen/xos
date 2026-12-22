/**
 * @file texture-frame.h
 * @brief Material texture bindings and transfer storage protected by a frame-slot fence.
 */

#ifndef NXR_ADAPTER_VULKAN_TEXTURE_FRAME_H
#define NXR_ADAPTER_VULKAN_TEXTURE_FRAME_H

#include "buffer.h"
#include "lit-textures.h"
#include "material-texture.h"
#include "texture-upload.h"

#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace XOS::Nerion {
class Texture;
class ColorLut;
}

namespace XOS::Nerion::Detail {

class VulkanTextureCache;
class VulkanSceneTarget;

/**
 * @brief Retain uploads and image bindings until the owning frame slot can be reused.
 */
class VulkanTextureFrame final {
public:

    /**
     * @brief Start with an empty descriptor pool and no staging storage.
     */
    explicit VulkanTextureFrame(VkDevice device) noexcept : device_(device) {
    }

    /**
     * @brief Drop descriptors after the frame fence has signaled.
     */
    ~VulkanTextureFrame() {
        vkDestroyDescriptorPool(device_, pool_, nullptr);
    }

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanTextureFrame(const VulkanTextureFrame&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanTextureFrame& operator=(const VulkanTextureFrame&) = delete;

    /** Called only after this slot's submission has completed. */
    void RetireUploads() noexcept {
        // Keep a modest reusable transfer buffer. Large one-off scene loads must
        // not pin hundreds of MiB of coherent memory in every idle frame slot.
        constexpr VkDeviceSize retainedBytes = 16ull << 20;
        if (staging_ && staging_->Size() > retainedBytes) {
            staging_.reset();
        }
    }

    /**
     * @brief Borrow the draw's material binding, or return null for an untextured basic draw.
     */
    [[nodiscard]] VkDescriptorSet At(std::size_t draw) const noexcept {
        const auto index = draws_[draw];
        return index ? descriptors_[index - 1] : VK_NULL_HANDLE;
    }

    /**
     * @brief Borrow the alpha texture descriptor of a mapped point draw.
     * @param draw Absolute packet index in the recorded frame.
     * @return Alpha map binding, or null for a draw that needs no point textures.
     */
    [[nodiscard]] VkDescriptorSet PointAlphaAt(std::size_t draw) const noexcept {
        const auto index = point_alpha_[draw];
        return index ? descriptors_[index - 1] : VK_NULL_HANDLE;
    }

    /**
     * @brief Borrow a retained lookup view by grading pass order.
     * @param pass Index among only the LUT passes in the recorded frame.
     * @return Native volume view available during the frame.
     */
    [[nodiscard]] VkImageView LookupAt(std::size_t pass) const noexcept {
        return lookup_views_[pass];
    }

    /**
     * @brief Borrow an uploaded overlay and its sampler for this submission.
     * @param source Backing CPU texture selected during preparation.
     * @return Resident image retained by the frame slot.
     */
    [[nodiscard]] const VulkanMaterialTexture& OverlayAt(const Texture& source) const {
        return *images_[indices_.at(&source)];
    }

private:

    friend class VulkanTextureCache;

    /**
     * @brief Device that owns the descriptor pool.
     */
    VkDevice device_;

    /**
     * @brief Pool reused only after this slot's GPU work has finished.
     */
    VkDescriptorPool pool_{};

    /**
     * @brief Descriptor set and sampled image capacities of the cached pool.
     */
    std::uint32_t capacity_{};
    std::uint32_t image_capacity_{};

    /**
     * @brief Reused mapped buffer for all newly visible textures in one submission.
     */
    std::unique_ptr<VulkanBuffer> staging_;

    /**
     * @brief Unique resident images, with basic maps before the additional lit maps.
     */
    std::vector<std::shared_ptr<VulkanMaterialTexture>> images_;

    /**
     * @brief Candidate images used to detect whether the current descriptors remain reusable.
     */
    std::vector<std::shared_ptr<VulkanMaterialTexture>> next_images_;

    /**
     * @brief Staged subresources grouped by image and ordered from base to smallest mip level.
     */
    std::vector<VulkanTextureUpload> uploads_;

    /**
     * @brief Descriptor index plus one for each mesh draw. Zero means no descriptor.
     */
    std::vector<std::size_t> draws_;

    /**
     * @brief Single-map descriptor index plus one for the second sampler of a Points draw.
     */
    std::vector<std::size_t> point_alpha_;

    /**
     * @brief Descriptor reused by draws that share the same complete texture tuple.
     */
    std::vector<VkDescriptorSet> descriptors_;

    /**
     * @brief Number of single-map descriptors before the multi-map lit descriptors.
     */
    std::size_t basic_count_{};

    /**
     * @brief Prefix of retained images referenced by the reusable material descriptors.
     */
    std::size_t material_image_count_{};

    /**
     * @brief Lit descriptor tuples in binding order and scratch for the next submission.
     */
    std::vector<std::array<std::size_t, vulkanLitMapCount>> lit_maps_;
    std::vector<std::array<std::size_t, vulkanLitMapCount>> next_lit_maps_;

    /**
     * @brief Own sampled cube images for as long as cached descriptors refer to them.
     */
    std::unordered_map<unsigned, std::shared_ptr<VulkanSceneTarget>> cube_images_;

    /**
     * @brief Linear clamp sampler shared by resident cube targets.
     */
    VkSampler cube_sampler_{};

    /**
     * @brief Scratch lookup for unique source textures in the current frame.
     */
    std::unordered_map<const Texture*, std::size_t> indices_;

    /**
     * @brief Per-submission volume indices and image views in grading pass order.
     */
    std::unordered_map<const ColorLut*, std::size_t> lookup_indices_;
    std::vector<VkImageView> lookup_views_;
};

}  // namespace XOS::Nerion::Detail
#endif
