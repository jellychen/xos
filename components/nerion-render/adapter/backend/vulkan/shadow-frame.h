/**
 * @file shadow-frame.h
 * @brief Retains a sampled depth atlas and per-view shadow bindings until the slot fence signals.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_SHADOW_FRAME_H
#define NXR_RENDER_ADAPTER_VULKAN_SHADOW_FRAME_H

#include "buffer.h"
#include "image.h"
#include "../../shadow-atlas-cache.h"

#include <memory>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

struct Frame;
class VulkanTransmissionTarget;

/**
 * @brief Reuse one atlas for the ordered scene views in a submitted frame slot.
 */
class VulkanShadowFrame final {
public:

    /**
     * @brief Borrow the device and query its uniform-buffer offset alignment.
     */
    explicit VulkanShadowFrame(const VulkanContext& context);

    /**
     * @brief Release the framebuffer before its attachment and retire the sampled bindings.
     */
    ~VulkanShadowFrame();

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanShadowFrame(const VulkanShadowFrame&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanShadowFrame& operator=(const VulkanShadowFrame&) = delete;

    /**
     * @brief Build the reusable depth-only pass and its read/write dependencies.
     */
    [[nodiscard]] static VkRenderPass CreateRenderPass(VkDevice device);

    /**
     * @brief Upload separate uniforms per shadowed view and bind the matching glass capture.
     * @param frame Compiled draw passes and shadow plans in submission order.
     * @param backdrops Captures ordered by the passes that include transmission.
     * @param renderPass Depth-only pass compatible with the shadow framebuffer.
     * @param layout Per-view sampler and uniform layout used by forward shading.
     */
    void Prepare(
        const Frame&                               frame,
        std::span<VulkanTransmissionTarget* const> backdrops,
        VkRenderPass                               renderPass,
        VkDescriptorSetLayout                      layout);

    /**
     * @brief Select reuse or schedule a new depth pass into this slot's atlas.
     * @param frame Compiled frame retaining the caster data.
     * @param plan Depth inputs for the view about to read the atlas.
     * @return True when a shadow raster pass must be encoded before the view.
     */
    [[nodiscard]] bool NeedsDepthPass(const Frame& frame, const ShadowPlan& plan);

    /**
     * @brief Forget any writer that a previous recording left unsubmitted.
     */
    void DiscardUnsubmittedDepth() noexcept;

    /**
     * @brief Commit the recorded atlas writes after successful queue submission.
     */
    void CommitDepth() noexcept;

    /**
     * @brief Borrow the shared atlas framebuffer for the next shadow pass.
     */
    [[nodiscard]] VkFramebuffer Framebuffer() const noexcept {
        return framebuffer_;
    }

    /**
     * @brief Borrow the depth and uniforms in shadowed-view order.
     */
    [[nodiscard]] VkDescriptorSet At(std::size_t index) const noexcept {
        return descriptors_[index];
    }

private:

    /**
     * @brief Grow the atlas to accommodate all the view footprints in the current submission.
     */
    void ReserveAtlas(PixelSize extent, VkRenderPass renderPass);

    /**
     * @brief Grow the descriptor and uniform storage when the view count exceeds its capacity.
     */
    void PrepareDescriptors(std::uint32_t count, VkDescriptorSetLayout layout);

    /**
     * @brief Borrowed device and aligned stride for consecutive shadow blocks.
     */
    const VulkanContext& context_;
    VkDeviceSize         uniform_stride_{};

    /**
     * @brief Shared depth image, attachment name and slot-local uniform storage.
     */
    std::unique_ptr<VulkanImage>  atlas_;
    VkFramebuffer                 framebuffer_{VK_NULL_HANDLE};
    std::unique_ptr<VulkanBuffer> uniforms_;

    /**
     * @brief Depth dependencies and whether their writer still belongs to an open recording.
     */
    ShadowAtlasCache depth_cache_;
    bool             depth_pending_{};

    /**
     * @brief Descriptor allocator and live bindings for this submission.
     */
    VkDescriptorPool             pool_{VK_NULL_HANDLE};
    std::vector<VkDescriptorSet> descriptors_;
};

}  // namespace XOS::Nerion::Detail
#endif
