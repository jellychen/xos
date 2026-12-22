/**
 * @file screen-scratch.cc
 * @brief Shares screen-lighting Vulkan targets without allocating one pair per scene.
 */

#include "screen-scratch.h"

#include <algorithm>

namespace XOS::Nerion::Detail {

/**
 * @brief Order color writes and sampled reads for one scratch or guide image.
 * @param commands Active graphics command buffer.
 * @param image Guide or scratch receiving this access.
 * @param sample True to read completed pixels, false before overwriting scratch.
 */
void ScreenColorLayout(VkCommandBuffer commands, VkImage image, bool sample) {
    const VkImageMemoryBarrier barrier{
        .sType         = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = sample ? VkAccessFlags{VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT} : VkAccessFlags{VK_ACCESS_SHADER_READ_BIT},
        .dstAccessMask = sample ? VkAccessFlags{VK_ACCESS_SHADER_READ_BIT} : VkAccessFlags{VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT},
        .oldLayout = sample ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = sample ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                            : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image               = image,
        .subresourceRange    = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}
    };
    // Several Views may reuse the gather and filter pair in order on this command buffer.
    constexpr auto color    = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    constexpr auto fragment = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    vkCmdPipelineBarrier(
        commands,
        sample ? color : fragment,
        sample ? fragment : color,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &barrier);
}

/**
 * @brief Find or create a low-resolution color-only scratch pair.
 * @param context Native allocation context.
 * @param slot Fenced owner of reusable attachments.
 * @param extent Half- or quarter-resolution dimensions.
 * @return Borrowed targets valid while the slot retains its cached pair.
 */
std::array<VulkanSceneTarget*, 2>
AcquireScreenScratch(const VulkanContext& context, VulkanFrameSlot& slot, PixelSize extent) {
    auto& cache = slot.screen_scratch_;
    auto  pair  = std::ranges::find_if(
        cache, [&](const auto& item) { return item[0]->color_.size_ == extent; });
    if (pair == cache.end()) {
        pair = cache.emplace(
            cache.end(),
            std::array{
                std::make_unique<VulkanSceneTarget>(
                    context, extent, true, false, VK_SAMPLE_COUNT_1_BIT),
                std::make_unique<VulkanSceneTarget>(
                    context, extent, true, false, VK_SAMPLE_COUNT_1_BIT)});
    }
    return {(*pair)[0].get(), (*pair)[1].get()};
}

}  // namespace XOS::Nerion::Detail
