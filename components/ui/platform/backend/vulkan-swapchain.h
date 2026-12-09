/**
 * @file vulkan-swapchain.h
 * @brief Direct Skia Vulkan presentation shared by desktop window systems.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_VULKAN_SWAPCHAIN_H
#define NXR_UI_PLATFORM_BACKEND_VULKAN_SWAPCHAIN_H

#if defined(NXR_UI_VULKAN)

#include "platform/window-metrics.h"

#include "include/core/SkSurface.h"
#include "include/private/gpu/vk/SkiaVulkan.h"

#include <functional>
#include <memory>

namespace XOS::UI::Detail {

/**
 * @brief Owns a Ganesh device and a native Vulkan swap chain for one window.
 */
class VulkanSwapchain final {
public:

    /**
     * @brief Window-system factory for the VkSurfaceKHR consumed by the swap chain.
     */
    using SurfaceFactory = std::function<VkSurfaceKHR(VkInstance, PFN_vkGetInstanceProcAddr)>;

    /**
     * @brief Load Vulkan and select a hardware queue that can present to the created surface.
     * @param platformExtension Window-system instance extension.
     * @param createSurface Native surface factory invoked after the instance is available.
     * @param alpha True to require premultiplied compositor alpha.
     */
    VulkanSwapchain(const char* platformExtension, const SurfaceFactory& createSurface, bool alpha);

    /**
     * @brief Drain and retire native graphics objects before the platform closes the window.
     */
    ~VulkanSwapchain();

    /**
     * @brief Report whether further Vulkan drawing can be attempted.
     * @return False for initialization or device failure.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Wrap the current native back buffer for a physical window size.
     * @param metrics Drawable geometry for this frame.
     * @return GPU surface, or empty while the swap chain is unavailable.
     */
    [[nodiscard]] sk_sp<SkSurface> Acquire(WindowMetrics metrics);

    /**
     * @brief Flush Skia on the presentation queue and present the acquired image.
     * @param frame Surface returned by Acquire.
     * @return True when Vulkan accepted the frame.
     */
    [[nodiscard]] bool Present(SkSurface& frame);

    /**
     * @brief Retire an acquired frame that the host discarded before presentation.
     */
    void Finish() noexcept;

private:

    /**
     * @brief Vulkan loader, device and swap-chain image state.
     */
    struct State;

    /**
     * @brief Native resources retained for the lifetime of this window renderer.
     */
    std::unique_ptr<State> state_;
};

}

#endif
#endif
