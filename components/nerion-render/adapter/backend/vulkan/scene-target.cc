/**
 * @file scene-target.cc
 * @brief Associates cached Vulkan color and depth images with a scene framebuffer.
 */

#include "scene-target.h"
#include "composite-pipeline.h"
#include "transmission-target.h"

#include <algorithm>
#include <array>
#include <bit>

namespace XOS::Nerion::Detail {

/**
 * @brief Allocate the retained or transient color image in the graph's requested format.
 * @param context Borrowed graphics context that must outlive the allocated resource.
 * @param size Physical dimensions in pixels.
 * @param hdr Whether the target stores HDR color.
 * @param sampleDepth Whether later passes must sample the depth attachment.
 * @param samples Native sample count of the scene framebuffer.
 * @param mirroredSamples Whether depth is used with the programmable mirrored positions.
 * @param transmissionBackdrop Whether the separate opaque resolve will be filtered in place.
 * @param canvasAverage Preserve display samples for the explicit resolve pass.
 */
VulkanSceneTarget::VulkanSceneTarget(
    const VulkanContext&  context,
    PixelSize             size,
    bool                  hdr,
    bool                  sampleDepth,
    VkSampleCountFlagBits samples,
    bool                  mirroredSamples,
    bool                  transmissionBackdrop,
    bool                  canvasAverage)
    : hdr_(hdr),
      sample_depth_(sampleDepth),
      samples_(samples),
      mirrored_samples_(mirroredSamples),
      transmission_backdrop_(transmissionBackdrop),
      canvas_average_(canvasAverage),
      color_(
          context,
          size,
          ColorFormat(hdr),
          color_usage_,
          transmissionBackdrop
              ? std::bit_width(static_cast<std::uint32_t>(std::max(size.width_, size.height_)))
              : 1u),
      device_(context.device_) {
    if (color_.mip_levels_ > 1) {
        const VkImageViewCreateInfo view{
            .sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image            = color_.image_,
            .viewType         = VK_IMAGE_VIEW_TYPE_2D,
            .format           = ColorFormat(hdr_),
            .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
        };
        CheckVulkan(
            vkCreateImageView(device_, &view, nullptr, &raster_color_),
            "Creating Vulkan opaque resolve attachment");
    }
}

/**
 * @brief Release the framebuffer before destroying its images.
 */
VulkanSceneTarget::~VulkanSceneTarget() {
    vkDestroyDescriptorPool(device_, canvas_pool_, nullptr);
    for (const auto framebuffer : ambient_framebuffers_) {
        vkDestroyFramebuffer(device_, framebuffer, nullptr);
    }
    vkDestroyFramebuffer(device_, scene_framebuffer_, nullptr);
    vkDestroyFramebuffer(device_, color_framebuffer_, nullptr);
    vkDestroyImageView(device_, raster_color_, nullptr);
}

/**
 * @brief Create the framebuffer layout for a scene or color-only render pass.
 * @param device Native device used to create or submit graphics resources.
 * @param hdr Whether the target stores HDR color.
 * @param depth Whether the render pass has a depth attachment.
 * @param colorLoad Load operation for the color attachment.
 * @param depthStore Store operation for the depth attachment.
 * @param depthLoad Load operation for the depth attachment.
 * @param samples Native sample count for raster color and depth attachments.
 * @param retainSamples Whether a following range will load multisample color.
 * @param guideMode Guide layout selection. Zero disables guides, two stores AO response,
 * and three stores the expanded GI and SSR response.
 * @param canvasAverage Preserve color samples for a separate floating-point resolve.
 * @return Owned Vulkan render pass on the supplied device.
 */
VkRenderPass VulkanSceneTarget::CreateRenderPass(
    VkDevice              device,
    bool                  hdr,
    bool                  depth,
    VkAttachmentLoadOp    colorLoad,
    VkAttachmentStoreOp   depthStore,
    VkAttachmentLoadOp    depthLoad,
    VkSampleCountFlagBits samples,
    bool                  retainSamples,
    unsigned              guideMode,
    bool                  canvasAverage) {
    /*
     * A shader resolve writes the final image itself. Omit the hardware
     * resolve attachment so the scene stores only its multisample color.
     */
    const bool                    multisampled = samples != VK_SAMPLE_COUNT_1_BIT;
    const bool                    resolve      = multisampled && !canvasAverage;
    const VkAttachmentDescription guide{
        .format         = hdr_format_,
        .samples        = VK_SAMPLE_COUNT_1_BIT,
        .loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp        = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout    = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    std::array attachments{
        VkAttachmentDescription{
                                .format         = ColorFormat(hdr),
                                .samples        = samples,
                                .loadOp         = colorLoad,
                                .storeOp        = !resolve || retainSamples ? VK_ATTACHMENT_STORE_OP_STORE
                                : VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                .stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                .initialLayout  = multisampled && colorLoad != VK_ATTACHMENT_LOAD_OP_LOAD
                                ? VK_IMAGE_LAYOUT_UNDEFINED
                                : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                .finalLayout    = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL        },
        VkAttachmentDescription{
                                .format         = depth_format_,
                                .samples        = samples,
                                .loadOp         = depthLoad,
                                .storeOp        = depthStore,
                                .stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                .initialLayout  = depthLoad == VK_ATTACHMENT_LOAD_OP_LOAD
                                ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                : VK_IMAGE_LAYOUT_UNDEFINED,
                                .finalLayout    = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL},
        VkAttachmentDescription{
                                .format         = ColorFormat(hdr),
                                .samples        = VK_SAMPLE_COUNT_1_BIT,
                                .loadOp         = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                .storeOp        = VK_ATTACHMENT_STORE_OP_STORE,
                                .stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                .initialLayout  = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                .finalLayout    = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL        },
        guide,
    };
    if (guideMode) {
        // The single-sample guide pass uses the slot otherwise reserved for MSAA resolve.
        attachments[2] = guide;
        attachments[3].format =
            guideMode == 3u ? VK_FORMAT_R32G32B32A32_UINT : VK_FORMAT_R32G32_UINT;
    }
    constexpr std::array colorAttachments{
        VkAttachmentReference{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
        VkAttachmentReference{2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
        VkAttachmentReference{3, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}
    };
    constexpr VkAttachmentReference depthAttachment{
        1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    constexpr VkAttachmentReference resolveAttachment{2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkSubpassDescription      subpass{
             .pipelineBindPoint       = VK_PIPELINE_BIND_POINT_GRAPHICS,
             .colorAttachmentCount    = guideMode ? 3u : 1u,
             .pColorAttachments       = colorAttachments.data(),
             .pResolveAttachments     = resolve ? &resolveAttachment : nullptr,
             .pDepthStencilAttachment = depth ? &depthAttachment : nullptr,
    };
    // Store and resume passes differ only in attachment load/store and initial layout. The
    // dependency is shared so one framebuffer and one set of pipelines work in all phases.
    constexpr VkPipelineStageFlags depthStages =
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkSubpassDependency dependency{
        .srcSubpass   = VK_SUBPASS_EXTERNAL,
        .dstSubpass   = 0,
        .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                        (depth ? depthStages | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : 0u),
        .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | (depth ? depthStages : 0u),
        .srcAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
            (depth
                 ? VkAccessFlags{VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT}
                 : 0u),
        .dstAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
            (depth
                 ? VkAccessFlags{VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT}
                 : 0u),
        .dependencyFlags = depth ? 0u : VkDependencyFlags{VK_DEPENDENCY_BY_REGION_BIT},
    };
    const VkRenderPassCreateInfo info{
        .sType           = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = guideMode ? 4u : (resolve ? 3u : (depth ? 2u : 1u)),
        .pAttachments    = attachments.data(),
        .subpassCount    = 1,
        .pSubpasses      = &subpass,
        .dependencyCount = 1,
        .pDependencies   = &dependency,
    };
    VkRenderPass result{};
    CheckVulkan(vkCreateRenderPass(device, &info, nullptr, &result), "Creating Vulkan render pass");
    return result;
}

/**
 * @brief Attach depth on first use as a 3D target and cache the framebuffer.
 * @param context Borrowed graphics context that must outlive the allocated resource.
 * @param renderPass Compatible render pass used by the framebuffer.
 */
void VulkanSceneTarget::PrepareScene(const VulkanContext& context, VkRenderPass renderPass) {
    if (!scene_framebuffer_) {
        if (!depth_) {
            const VkImageUsageFlags use =
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                (sample_depth_ ? VkImageUsageFlags{VK_IMAGE_USAGE_SAMPLED_BIT} : 0u);
            const VkImageCreateFlags flags =
                mirrored_samples_
                    ? VkImageCreateFlags{VK_IMAGE_CREATE_SAMPLE_LOCATIONS_COMPATIBLE_DEPTH_BIT_EXT}
                    : 0u;
            depth_.emplace(context, color_.size_, depth_format_, use, 1, 1, samples_, flags);
        }
        if (samples_ != VK_SAMPLE_COUNT_1_BIT && !multisample_) {
            multisample_.emplace(
                context,
                color_.size_,
                ColorFormat(hdr_),
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                    (canvas_average_ ? VkImageUsageFlags{VK_IMAGE_USAGE_SAMPLED_BIT} : 0u),
                1,
                1,
                samples_);
        }
        // The resolve attachment follows raster color and depth in the render pass layout.
        const auto       color = RasterColorView();
        const std::array views{multisample_ ? multisample_->view_ : color, depth_->view_, color};
        scene_framebuffer_ = CreateFramebuffer(
            renderPass, std::span{views}.first(multisample_ && !canvas_average_ ? 3 : 2));
    }
}

void VulkanSceneTarget::PrepareCanvasResolve(VulkanCompositePipeline& pipeline) {
    PrepareColor(pipeline.PrepareRaster(false));
    if (!canvas_samples_) {
        /*
         * Publish only after allocation succeeds. A failed allocation can
         * retry without exposing an uninitialized descriptor to a draw.
         */
        VkDescriptorSet binding{};
        unsigned        capacity{};
        pipeline.Prepare(canvas_pool_, capacity, std::span{&binding, 1});
        pipeline.Bind(binding, multisample_->view_);
        canvas_samples_ = binding;
    }
}

/**
 * @brief Create one compatible framebuffer for fullscreen writes with no depth attachment.
 * @param renderPass Compatible render pass used by the framebuffer.
 */
void VulkanSceneTarget::PrepareColor(VkRenderPass renderPass) {
    if (!color_framebuffer_) {
        const auto color   = RasterColorView();
        color_framebuffer_ = CreateFramebuffer(renderPass, std::span{&color, 1});
    }
}

/**
 * @brief Keep a stable glass descriptor for the same auxiliary resolved image across frames.
 * @param context Borrowed device that owns the color image.
 * @param layout Scene input layout that will sample this backdrop.
 * @return Native binding protected by the parent frame slot.
 */
VulkanTransmissionTarget& VulkanSceneTarget::PrepareTransmission(
    const VulkanContext&  context,
    VkDescriptorSetLayout layout) {
    if (!transmission_) {
        transmission_ =
            std::make_unique<VulkanTransmissionTarget>(context, color_, ColorFormat(hdr_), layout);
    }
    return *transmission_;
}

/**
 * @brief Prepare the optional AO guides after the standard color/depth resources exist.
 */
void VulkanSceneTarget::PrepareAmbient(
    const VulkanContext& context,
    VkRenderPass         renderPass,
    bool                 fullResponse) {
    auto& framebuffer = ambient_framebuffers_[fullResponse];
    if (framebuffer) {
        return;
    }
    constexpr auto usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (!normal_) {
        normal_.emplace(context, color_.size_, hdr_format_, usage);
    }
    auto& response = responses_[fullResponse];
    if (!response) {
        const auto format = fullResponse ? VK_FORMAT_R32G32B32A32_UINT : VK_FORMAT_R32G32_UINT;
        response.emplace(context, color_.size_, format, usage);
    }
    const std::array views{RasterColorView(), depth_->view_, normal_->view_, response->view_};
    framebuffer = CreateFramebuffer(renderPass, views);
}

/**
 * @brief Create a framebuffer from the ordered views in the requested render pass.
 * @param renderPass Compatible render pass used by the framebuffer.
 * @param attachments Image views ordered as required by the render pass.
 * @return Owned framebuffer for the ordered attachment views.
 */
VkFramebuffer VulkanSceneTarget::CreateFramebuffer(
    VkRenderPass                 renderPass,
    std::span<const VkImageView> attachments) const {
    const VkFramebufferCreateInfo create{
        .sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .renderPass      = renderPass,
        .attachmentCount = static_cast<uint32_t>(attachments.size()),
        .pAttachments    = attachments.data(),
        .width           = static_cast<uint32_t>(color_.size_.width_),
        .height          = static_cast<uint32_t>(color_.size_.height_),
        .layers          = 1,
    };
    VkFramebuffer result{};
    CheckVulkan(
        vkCreateFramebuffer(device_, &create, nullptr, &result),
        "Creating Vulkan scene framebuffer");
    return result;
}

}  // namespace XOS::Nerion::Detail
