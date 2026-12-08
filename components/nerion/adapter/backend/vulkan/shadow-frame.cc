/**
 * @file shadow-frame.cc
 * @brief Prepare Vulkan atlas attachments, descriptor sets, and shadow uniforms.
 */

#include "shadow-frame.h"
#include "scene-target.h"
#include "transmission-target.h"
#include "../../frame.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Borrow the device and query its uniform-buffer offset alignment.
 * @param context Borrowed graphics context that must outlive the allocated resource.
 */
VulkanShadowFrame::VulkanShadowFrame(const VulkanContext& context) : context_(context) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(context.physical_, &properties);
    const auto alignment = properties.limits.minUniformBufferOffsetAlignment;
    uniform_stride_      = (sizeof(ShadowUniforms) + alignment - 1) & ~(alignment - 1);
}

/**
 * @brief Release the framebuffer before its attachment and retire the sampled bindings.
 */
VulkanShadowFrame::~VulkanShadowFrame() {
    vkDestroyDescriptorPool(context_.device_, pool_, nullptr);
    vkDestroyFramebuffer(context_.device_, framebuffer_, nullptr);
}

/**
 * @brief Build the reusable depth-only pass and its read/write dependencies.
 * @param device Native device used to create or submit graphics resources.
 * @return Owned Vulkan render pass on the supplied device.
 */
VkRenderPass VulkanShadowFrame::CreateRenderPass(VkDevice device) {
    constexpr VkAttachmentDescription depth{
        .format         = VulkanSceneTarget::depth_format_,
        .samples        = VK_SAMPLE_COUNT_1_BIT,
        .loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp        = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout    = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    constexpr VkAttachmentReference attachment{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    const VkSubpassDescription      subpass{
             .pipelineBindPoint       = VK_PIPELINE_BIND_POINT_GRAPHICS,
             .pDepthStencilAttachment = &attachment};
    constexpr auto depthStages =
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr auto fragmentStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    constexpr auto depthWrite    = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    // The previous view can sample any tile. Synchronize globally when clearing or sampling
    // the atlas, including a write after a view that had no visible receiver.
    constexpr std::array dependencies{
        VkSubpassDependency{
                            VK_SUBPASS_EXTERNAL,                   0,
                            depthStages | fragmentStage,
                            depthStages,depthWrite | VK_ACCESS_SHADER_READ_BIT,
                            depthWrite | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
                            0},
        VkSubpassDependency{
                            0, VK_SUBPASS_EXTERNAL,
                            depthStages, fragmentStage,
                            depthWrite,                   VK_ACCESS_SHADER_READ_BIT,
                            0}
    };
    const VkRenderPassCreateInfo info{
        .sType           = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments    = &depth,
        .subpassCount    = 1,
        .pSubpasses      = &subpass,
        .dependencyCount = static_cast<std::uint32_t>(dependencies.size()),
        .pDependencies   = dependencies.data()};
    VkRenderPass pass{};
    CheckVulkan(vkCreateRenderPass(device, &info, nullptr, &pass), "Creating Vulkan shadow pass");
    return pass;
}

/**
 * @brief Grow the atlas to accommodate all the view footprints in the current submission.
 * @param extent Image dimensions in pixels.
 * @param renderPass Compatible render pass used by the framebuffer.
 */
void VulkanShadowFrame::ReserveAtlas(PixelSize extent, VkRenderPass renderPass) {
    if (atlas_ && atlas_->size_.width_ >= extent.width_ &&
        atlas_->size_.height_ >= extent.height_) {
        return;
    }
    constexpr auto format = VulkanSceneTarget::depth_format_;
    constexpr auto usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VkImageFormatProperties limits{};
    CheckVulkan(
        vkGetPhysicalDeviceImageFormatProperties(
            context_.physical_,
            format,
            VK_IMAGE_TYPE_2D,
            VK_IMAGE_TILING_OPTIMAL,
            usage,
            0,
            &limits),
        "Checking Vulkan sampled shadow depth format");
    if (static_cast<std::uint32_t>(extent.width_) > limits.maxExtent.width ||
        static_cast<std::uint32_t>(extent.height_) > limits.maxExtent.height) {
        throw std::length_error("Vulkan shadow atlas exceeds the device image extent");
    }
    auto atlas = std::make_unique<VulkanImage>(context_, extent, format, usage);
    const VkFramebufferCreateInfo info{
        .sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .renderPass      = renderPass,
        .attachmentCount = 1,
        .pAttachments    = &atlas->view_,
        .width           = static_cast<std::uint32_t>(extent.width_),
        .height          = static_cast<std::uint32_t>(extent.height_),
        .layers          = 1};
    VkFramebuffer framebuffer{};
    CheckVulkan(
        vkCreateFramebuffer(context_.device_, &info, nullptr, &framebuffer),
        "Creating Vulkan shadow framebuffer");
    vkDestroyFramebuffer(context_.device_, framebuffer_, nullptr);
    framebuffer_ = framebuffer;
    atlas_       = std::move(atlas);
    // A larger image contains no reusable light-space depth and has no sampled layout yet.
    depth_cache_.Invalidate();
    depth_pending_ = false;
}

/**
 * @brief Skip unchanged rigid depth with the slot's previous writes fenced or ordered in-recording.
 * @param frame Compiled frame retaining the caster data.
 * @param plan Light projections and raster inputs for the next shadowed view.
 * @return True when to encode a render pass that clears and fills the atlas.
 */
bool VulkanShadowFrame::NeedsDepthPass(const Frame& frame, const ShadowPlan& plan) {
    if (depth_cache_.MatchOrRemember(frame, plan)) {
        return false;
    }
    depth_pending_ = true;
    return true;
}

/**
 * @brief Invalidate speculative contents before resetting an abandoned command buffer.
 */
void VulkanShadowFrame::DiscardUnsubmittedDepth() noexcept {
    if (depth_pending_) {
        depth_cache_.Invalidate();
        depth_pending_ = false;
    }
}

/**
 * @brief Let the frame fence guard reuse in the next recording of this slot.
 */
void VulkanShadowFrame::CommitDepth() noexcept {
    depth_pending_ = false;
}

/**
 * @brief Grow the descriptor and uniform storage when the view count exceeds its capacity.
 * @param count Number of entries the operation must handle.
 * @param layout Compatible layout that defines how the resources are bound.
 */
void VulkanShadowFrame::PrepareDescriptors(std::uint32_t count, VkDescriptorSetLayout layout) {
    // The submission fence has retired old reads, so existing sets can be written in place.
    if (count <= descriptors_.size()) {
        return;
    }
    const auto sets     = std::bit_ceil(count);
    auto       uniforms = std::make_unique<VulkanBuffer>(
        context_, sets * uniform_stride_, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    const std::vector<VkDescriptorSetLayout> layouts(sets, layout);
    std::vector<VkDescriptorSet>             descriptors(sets);
    const std::array                         sizes{
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * sets},
        VkDescriptorPoolSize{        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,     sets}
    };
    const VkDescriptorPoolCreateInfo info{
        .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets       = sets,
        .poolSizeCount = static_cast<std::uint32_t>(sizes.size()),
        .pPoolSizes    = sizes.data()};
    VkDescriptorPool pool{};
    CheckVulkan(
        vkCreateDescriptorPool(context_.device_, &info, nullptr, &pool),
        "Creating Vulkan shadow descriptor pool");
    try {
        const VkDescriptorSetAllocateInfo allocation{
            .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool     = pool,
            .descriptorSetCount = sets,
            .pSetLayouts        = layouts.data()};
        CheckVulkan(
            vkAllocateDescriptorSets(context_.device_, &allocation, descriptors.data()),
            "Allocating Vulkan shadow descriptors");
    } catch (...) {
        vkDestroyDescriptorPool(context_.device_, pool, nullptr);
        throw;
    }
    vkDestroyDescriptorPool(context_.device_, pool_, nullptr);
    uniforms_    = std::move(uniforms);
    descriptors_ = std::move(descriptors);
    pool_        = pool;
}

/**
 * @brief Upload separate uniforms per shadowed view and bind the matching glass capture.
 * @param frame Compiled draw passes and shadow plans in submission order.
 * @param backdrops Captures ordered by the passes that include transmission.
 * @param renderPass Depth-only pass compatible with the shadow framebuffer.
 * @param layout Per-view sampler and uniform layout used by forward shading.
 */
void VulkanShadowFrame::Prepare(
    const Frame&                               frame,
    std::span<VulkanTransmissionTarget* const> backdrops,
    VkRenderPass                               renderPass,
    VkDescriptorSetLayout                      layout) {
    PixelSize   extent{};
    std::size_t count = 0;
    // A single atlas covers the largest footprint. Smaller views clear and sample their own tiles.
    for (const auto& pass : frame.passes_) {
        if (const auto* draw = std::get_if<DrawPass>(&pass); draw && draw->shadows_) {
            const auto view = draw->shadows_->Extent();
            extent.width_   = std::max(extent.width_, view.width_);
            extent.height_  = std::max(extent.height_, view.height_);
            ++count;
        }
    }
    if (count == 0) {
        return;
    }
    if (count > (std::numeric_limits<std::uint32_t>::max() >> 2)) {
        throw std::length_error("Too many shadowed Vulkan views");
    }
    ReserveAtlas(extent, renderPass);
    PrepareDescriptors(static_cast<std::uint32_t>(count), layout);
    const VkDescriptorImageInfo depth{
        VK_NULL_HANDLE, atlas_->view_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    std::size_t backdropIndex = 0;
    std::size_t view          = 0;
    for (const auto& pass : frame.passes_) {
        const auto* draw = std::get_if<DrawPass>(&pass);
        if (!draw) {
            continue;
        }
        const auto* capture = draw->transmission_start_ ? backdrops[backdropIndex++] : nullptr;
        if (!draw->shadows_) {
            continue;
        }
        auto       uniforms = draw->shadows_->uniforms_;
        const auto offset   = view * uniform_stride_;
        uniforms.atlas_.y   = 1.0f / atlas_->size_.width_;
        uniforms.atlas_.z   = 1.0f / atlas_->size_.height_;
        std::memcpy(uniforms_->Bytes().data() + offset, &uniforms, sizeof(uniforms));
        const auto                   set = descriptors_[view++];
        const VkDescriptorBufferInfo block{uniforms_->buffer_, offset, sizeof(uniforms)};
        const VkDescriptorImageInfo  color{
            VK_NULL_HANDLE,
            capture ? capture->View() : VK_NULL_HANDLE,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const std::array writes{
            VkWriteDescriptorSet{
                                 .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                 .dstSet          = set,
                                 .dstBinding      = 1,
                                 .descriptorCount = 1,
                                 .descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                 .pImageInfo      = &depth},
            VkWriteDescriptorSet{
                                 .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                 .dstSet          = set,
                                 .dstBinding      = 2,
                                 .descriptorCount = 1,
                                 .descriptorType  = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                                 .pBufferInfo     = &block},
            VkWriteDescriptorSet{
                                 .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                 .dstSet          = set,
                                 .dstBinding      = 0,
                                 .descriptorCount = 1,
                                 .descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                 .pImageInfo      = &color}
        };
        // The no-transmission fragment never accesses binding zero.
        vkUpdateDescriptorSets(context_.device_, capture ? 3u : 2u, writes.data(), 0, nullptr);
    }
}

}  // namespace XOS::Nerion::Detail
