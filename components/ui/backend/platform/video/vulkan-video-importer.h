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

/**
 * @brief Negotiate optional device extensions and retain imported planes through GPU completion.
 */
class VulkanVideoImporter final : public VideoImporter {
public:

    /**
     * @brief Append only a complete, advertised platform extension set for this adapter.
     * @param instance Native instance handle.
     * @param get Get.
     * @param physical Physical device selected for rendering.
     * @param names Registered names in display order.
     * @return True if the operation succeeds.
     */
    static bool Enable(
        VkInstance                instance,
        PFN_vkGetInstanceProcAddr get,
        VkPhysicalDevice          physical,
        std::vector<const char*>& names);

    /**
     * @brief Resolve import functions using the swap chain's own loader.
     * @param context Context for the current operation.
     * @param instance Native instance handle.
     * @param physical Physical device selected for rendering.
     * @param device Native device for this operation.
     * @param get Get.
     * @param load Load.
     */
    VulkanVideoImporter(
        GrDirectContext&          context,
        VkInstance                instance,
        VkPhysicalDevice          physical,
        VkDevice                  device,
        PFN_vkGetInstanceProcAddr get,
        PFN_vkGetDeviceProcAddr   load);

    /**
     * @brief Destroy views before the owning VkDevice is released.
     */
    ~VulkanVideoImporter() override;

    /**
     * @brief Return false for incomplete driver dispatch even when extensions were advertised.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] bool Available() const noexcept override;

    /**
     * @brief Match the actual platform interop protocol.
     * @return Frame format negotiated with the video decoder.
     */
    [[nodiscard]] AV::FrameOutput Output() const noexcept override;

    /**
     * @brief Publish the whole picture or none of it. A partial plane import cannot be sampled.
     * @param source Source of the operation.
     * @param info Metadata for the current operation.
     * @return Imported image, or null when this path cannot handle the frame.
     */
    sk_sp<SkImage> Import(
        const std::shared_ptr<const AV::VideoSurface>& source,
        const SkYUVAInfo&                              info) override;

    /**
     * @brief Release ownership back to the producer after the last draw.
     * @param shutdown Shutdown.
     */
    void Collect(bool shutdown = false);

private:

    struct Picture;

    /**
     * @brief Validate image capabilities, import one allocation and wrap its view.
     * @param picture Recorded drawing commands.
     * @param index Zero-based position in the collection.
     * @param size Requested dimensions.
     * @return True if the operation succeeds.
     */
    bool ImportPlane(Picture& picture, int index, SkISize size);

    /**
     * @brief Unwind partial imports in the same order as completed ones.
     * @param picture Recorded drawing commands.
     */
    void Destroy(Picture& picture) noexcept;

    /**
     * @brief Physical adapter used to query supported formats and memory types.
     */
    VkPhysicalDevice physical_;

    /**
     * @brief Logical device associated with the native resources.
     */
    VkDevice device_;

    /**
     * @brief Supported external image formats.
     */
    PFN_vkGetPhysicalDeviceImageFormatProperties2 formats_{};

    /**
     * @brief Device dispatch entry for image creation.
     */
    PFN_vkCreateImage create_{};

    /**
     * @brief Device dispatch entry for image destruction.
     */
    PFN_vkDestroyImage destroy_{};

    /**
     * @brief Query for image memory requirements.
     */
    PFN_vkGetImageMemoryRequirements requirements_{};

    /**
     * @brief Device memory allocation entry point.
     */
    PFN_vkAllocateMemory allocate_{};

    /**
     * @brief Device memory release entry point.
     */
    PFN_vkFreeMemory free_{};

    /**
     * @brief Entry point attaching imported memory to an image.
     */
    PFN_vkBindImageMemory bind_{};

    /**
     * @brief Query for physical device format properties.
     */
    PFN_vkVoidFunction properties_{};
#if !defined(_WIN32)
    /**
     * @brief Supported external memory layout modifiers.
     */
    PFN_vkGetPhysicalDeviceFormatProperties2 modifiers_{};

    /**
     * @brief One modifier per VkFormat.
     */
    std::array<std::optional<std::uint64_t>, 4> verified_{};
#endif
    /**
     * @brief Limit outstanding decoder references.
     */
    std::array<std::shared_ptr<Picture>, 8> pictures_{};
};

}  // namespace XOS::UI::Detail
#endif
