/**
 * @file vulkan-video-importer.h
 * @brief Borrow native decoder memory on the selected Vulkan presentation device.
 */

#ifndef XOS_UI_VULKAN_VIDEO_IMPORTER_H
#define XOS_UI_VULKAN_VIDEO_IMPORTER_H

#include "../../../renderer/video/video-importer.h"
#include "include/private/gpu/vk/SkiaVulkan.h"

#include <array>
#include <optional>
#include <vector>

namespace XOS::UI::Detail {

/** @brief Negotiate optional device extensions and retain imported planes through GPU completion.
 */
class VulkanVideoImporter final : public VideoImporter {
public:

    /** @brief Append only a complete, advertised platform extension set for this adapter. */
    static bool Enable(
        VkInstance                instance,
        PFN_vkGetInstanceProcAddr get,
        VkPhysicalDevice          physical,
        std::vector<const char*>& names);

    /** @brief Resolve import functions using the swap chain's own loader. */
    VulkanVideoImporter(
        GrDirectContext&          context,
        VkInstance                instance,
        VkPhysicalDevice          physical,
        VkDevice                  device,
        PFN_vkGetInstanceProcAddr get,
        PFN_vkGetDeviceProcAddr   load);
    /** @brief Destroy views before the owning VkDevice is released. */
    ~VulkanVideoImporter() override;

    [[nodiscard]] bool            Available() const noexcept override;
    [[nodiscard]] AV::FrameOutput Output() const noexcept override;
    sk_sp<SkImage>                Import(
                       const std::shared_ptr<const AV::VideoSurface>& source,
                       const SkYUVAInfo&                              info) override;

    /** @brief Release ownership back to the producer after the last draw. */
    void Collect(bool shutdown = false);

private:

    struct Picture;
    /** @brief Validate image capabilities, import one allocation and wrap its view. */
    bool ImportPlane(Picture& picture, int index, SkISize size);
    void Destroy(Picture& picture) noexcept;

    VkPhysicalDevice                              physical_;
    VkDevice                                      device_;
    PFN_vkGetPhysicalDeviceImageFormatProperties2 formats_{};
    PFN_vkCreateImage                             create_{};
    PFN_vkDestroyImage                            destroy_{};
    PFN_vkGetImageMemoryRequirements              requirements_{};
    PFN_vkAllocateMemory                          allocate_{};
    PFN_vkFreeMemory                              free_{};
    PFN_vkBindImageMemory                         bind_{};
    PFN_vkVoidFunction                            properties_{};
#if !defined(_WIN32)
    PFN_vkGetPhysicalDeviceFormatProperties2    modifiers_{};
    std::array<std::optional<std::uint64_t>, 4> verified_{};  ///< One modifier per VkFormat.
#endif
    std::array<std::shared_ptr<Picture>, 8> pictures_{};  ///< Limit outstanding decoder references.
};

}  // namespace XOS::UI::Detail
#endif
