/**
 * @file scene-target.h
 * @brief Cached Vulkan color and depth attachments for the basic scene pass.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_SCENE_TARGET_H
#define NXR_RENDER_ADAPTER_VULKAN_SCENE_TARGET_H

#include "image.h"

#include <array>
#include <memory>
#include <optional>
#include <span>

namespace XOS::Nerion::Detail {

class VulkanTransmissionTarget;
class VulkanCompositePipeline;

/**
 * @brief Owns the framebuffer and attachments for one reusable frame target.
 */
class VulkanSceneTarget final {
public:

    /**
     * @brief Allocate the retained or transient color image in the graph's requested format.
     * @param context Device that owns the attachments.
     * @param size Target extent in pixels.
     * @param hdr Whether to store linear HDR color.
     * @param sampleDepth Whether a later pass needs to sample depth.
     * @param samples Native sample count before color resolve.
     * @param mirroredSamples Allocate a depth attachment compatible with the canvas pattern.
     * @param transmissionBackdrop Whether to allocate the resolved image's lower mip levels.
     * @param canvasAverage Store samples for a floating-point display resolve.
     */
    VulkanSceneTarget(
        const VulkanContext&  context,
        PixelSize             size,
        bool                  hdr,
        bool                  sampleDepth,
        VkSampleCountFlagBits samples,
        bool                  mirroredSamples      = false,
        bool                  transmissionBackdrop = false,
        bool                  canvasAverage        = false);

    /**
     * @brief Release the framebuffer before destroying its images.
     */
    ~VulkanSceneTarget();

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanSceneTarget(const VulkanSceneTarget&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanSceneTarget& operator=(const VulkanSceneTarget&) = delete;

    /**
     * @brief Destination format shared by the scene pipeline and readback path.
     */
    static constexpr auto color_format_ = VK_FORMAT_R8G8B8A8_UNORM;

    /**
     * @brief Scene-linear color format for highlights and blending before final output.
     */
    static constexpr auto hdr_format_ = VK_FORMAT_R16G16B16A16_SFLOAT;

    /**
     * @brief Select the actual Vulkan format used for the corresponding graph target.
     */
    [[nodiscard]] static constexpr VkFormat ColorFormat(bool hdr) noexcept {
        return hdr ? hdr_format_ : color_format_;
    }

    /**
     * @brief Bind, clear, copy and sample the same image across the View Tree.
     */
    static constexpr VkImageUsageFlags color_usage_ =
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    /**
     * @brief Depth format used by the device's initial scene render pass.
     */
    static constexpr auto depth_format_ = VK_FORMAT_D32_SFLOAT;

    /**
     * @brief Create the framebuffer layout for a scene or color-only render pass.
     */
    [[nodiscard]] static VkRenderPass CreateRenderPass(
        VkDevice              device,
        bool                  hdr,
        bool                  depth,
        VkAttachmentLoadOp    colorLoad,
        VkAttachmentStoreOp   depthStore    = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        VkAttachmentLoadOp    depthLoad     = VK_ATTACHMENT_LOAD_OP_CLEAR,
        VkSampleCountFlagBits samples       = VK_SAMPLE_COUNT_1_BIT,
        bool                  retainSamples = false,
        unsigned              guideMode     = 0,
        bool                  canvasAverage = false);

    /**
     * @brief Attach depth on first use as a 3D target and cache the framebuffer.
     */
    void PrepareScene(const VulkanContext& context, VkRenderPass renderPass);

    /**
     * @brief Attach single-sample world normals and ambient radiance to the opaque framebuffer.
     * @param context Device for the two sampleable guide images.
     * @param renderPass Opaque pass with color, depth and the two guides in this order.
     */
    void PrepareAmbient(const VulkanContext& context, VkRenderPass renderPass, bool fullResponse);

    /**
     * @brief Create one compatible framebuffer for fullscreen writes with no depth attachment.
     */
    void PrepareColor(VkRenderPass renderPass);

    /**
     * @brief Bind the immutable sample view once for this target's lifetime.
     * @param pipeline Device-owned display resolve pipeline.
     */
    void PrepareCanvasResolve(VulkanCompositePipeline& pipeline);

    /**
     * @brief Borrow the four-sample image for the raster-to-fragment barrier.
     * @return Native image after PrepareCanvasResolve().
     */
    [[nodiscard]] VkImage CanvasSamples() const noexcept {
        return multisample_->image_;
    }

    /**
     * @brief Bind the full resolved color chain to the forward pass on first use.
     * @param context Borrowed device that owns color_.
     * @param layout Scene input layout that will sample the backdrop.
     * @return Borrowed binding kept alive by this target's frame slot.
     */
    [[nodiscard]] VulkanTransmissionTarget& PrepareTransmission(
        const VulkanContext&  context,
        VkDescriptorSetLayout layout);

    /**
     * @brief Borrow the depth allocation after PrepareScene() has attached it.
     */
    [[nodiscard]] const VulkanImage& Depth() const noexcept {
        return *depth_;
    }

    /**
     * @brief True when this target retains floating-point scene radiance.
     */
    const bool hdr_;

    /**
     * @brief True when depth can also be bound as a shader input.
     */
    const bool sample_depth_;

    /**
     * @brief Native sample count shared by the scene's raster color and depth images.
     */
    const VkSampleCountFlagBits samples_;

    /**
     * @brief Whether the depth attachment accepts the top-down mirrored coverage pattern.
     */
    const bool mirrored_samples_;

    /**
     * @brief Whether the resolved color also stores its independently filtered lower levels.
     */
    const bool transmission_backdrop_;

    /**
     * @brief True when the color samples are consumed by an explicit resolve.
     */
    const bool canvas_average_;

    /**
     * @brief Cached binding referencing this target's immutable multisample view.
     */
    VkDescriptorSet canvas_samples_{};

    /**
     * @brief Loaded when drawing meshes, then available for presentation or copy.
     */
    VulkanImage color_;

    /**
     * @brief Framebuffer used by depth-tested draws, after PrepareScene().
     */
    VkFramebuffer scene_framebuffer_{VK_NULL_HANDLE};

    /**
     * @brief Opaque framebuffer with AO guides, created only for requesting Views.
     */
    std::array<VkFramebuffer, 2> ambient_framebuffers_{};

    /**
     * @brief Shading normal and removable diffuse ambient radiance in framebuffer coordinates.
     */
    std::optional<VulkanImage> normal_;

    /**
     * @brief Opaque ambient-only or combined ambient, diffuse and specular response textures.
     */
    std::array<std::optional<VulkanImage>, 2> responses_;

    /**
     * @brief Framebuffer used by compositing and fullscreen effects, after PrepareColor().
     */
    VkFramebuffer color_framebuffer_{VK_NULL_HANDLE};

private:

    /**
     * @brief Select the view of mip zero required by Vulkan framebuffer attachments.
     * @return Attachment image view for the lifetime of this target.
     */
    [[nodiscard]] VkImageView RasterColorView() const noexcept {
        return raster_color_ ? raster_color_ : color_.view_;
    }

    /**
     * @brief Create a framebuffer from the ordered views in the requested render pass.
     */
    [[nodiscard]] VkFramebuffer CreateFramebuffer(
        VkRenderPass                 renderPass,
        std::span<const VkImageView> attachments) const;

    /**
     * @brief Depth allocation used only by 3D draws.
     */
    std::optional<VulkanImage> depth_;

    /**
     * @brief Color samples used by the scene pass and resolved into color_.
     */
    std::optional<VulkanImage> multisample_;

    /**
     * @brief Own the single sampling descriptor until the target is retired.
     */
    VkDescriptorPool canvas_pool_{};

    /**
     * @brief Mip-zero-only view used when color_'s sampling view spans the whole chain.
     */
    VkImageView raster_color_{VK_NULL_HANDLE};

    /**
     * @brief Cached sampling descriptor destroyed before the resolved image is released.
     */
    std::unique_ptr<VulkanTransmissionTarget> transmission_;

    /**
     * @brief Borrowed parent device.
     */
    VkDevice device_;
};

}  // namespace XOS::Nerion::Detail
#endif
