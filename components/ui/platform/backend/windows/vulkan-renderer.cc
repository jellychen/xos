/**
 * @file vulkan-renderer.cc
 * @brief Connects Skia's Vulkan swap chain to a native Win32 child drawable.
 */

#include "vulkan-renderer.h"

#if defined(NXR_UI_VULKAN)

#include "platform/backend/vulkan-swapchain.h"

#include <vulkan/vulkan_win32.h>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Keeps the Vulkan WSI drawable independent of the main window's GDI transport.
 */
class VulkanRenderer final : public Win32GpuRenderer {
public:

    /**
     * @brief Initialize a hardware Vulkan context for the current window.
     * @param window Borrowed host HWND.
     * @param layered True for premultiplied alpha presentation.
     */
    VulkanRenderer(HWND window, bool layered) : drawable_(CreateGpuDrawable(window, layered)) {
        if (drawable_) {
            const auto create = [this](VkInstance instance, PFN_vkGetInstanceProcAddr getProc) {
                const auto createSurface = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(
                    getProc(instance, "vkCreateWin32SurfaceKHR"));
                VkWin32SurfaceCreateInfoKHR info{};
                info.sType           = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
                info.hinstance       = GetModuleHandleW(nullptr);
                info.hwnd            = drawable_;
                VkSurfaceKHR surface = VK_NULL_HANDLE;
                if (!createSurface ||
                    createSurface(instance, &info, nullptr, &surface) != VK_SUCCESS) {
                    surface = VK_NULL_HANDLE;
                }
                return surface;
            };
            chain_ = std::make_unique<VulkanSwapchain>(
                VK_KHR_WIN32_SURFACE_EXTENSION_NAME, create, layered);
        }
    }

    /**
     * @brief Release all Vulkan references before destroying the child window.
     */
    ~VulkanRenderer() override {
        chain_.reset();
        if (drawable_ && IsWindow(drawable_)) {
            DestroyWindow(drawable_);
        }
    }

    /**
     * @brief Check that the GPU and its Win32 drawable can still present.
     * @return True when the selected device remains operational.
     */
    [[nodiscard]] bool IsValid() const noexcept override {
        return chain_ && chain_->IsValid() && IsWindow(drawable_);
    }

    /**
     * @brief Get the child window that owns the Vulkan surface.
     * @return Borrowed HWND for the lifetime of this renderer.
     */
    [[nodiscard]] HWND GetNativeDrawable() const noexcept override {
        return drawable_;
    }

    /**
     * @brief Resize the native child before acquiring a matching swap-chain image.
     * @param metrics Current physical window size.
     * @return Vulkan image wrapped as a Ganesh surface.
     */
    [[nodiscard]] sk_sp<SkSurface> Acquire(WindowMetrics metrics) override {
        if (size_.width() != metrics.pixel_width_ || size_.height() != metrics.pixel_height_) {
            if (!SizeGpuDrawable(drawable_, metrics)) {
                chain_.reset();
                return {};
            }
            size_ = SkISize::Make(metrics.pixel_width_, metrics.pixel_height_);
        }
        return chain_->Acquire(metrics);
    }

    /**
     * @brief Queue the image for presentation using Vulkan WSI.
     * @param surface Current Vulkan-backed frame.
     * @return True after the native compositor queued the image.
     */
    [[nodiscard]] bool Present(SkSurface& surface) override {
        if (!chain_->Present(surface)) {
            return false;
        }
        ValidateRect(drawable_, nullptr);
        return true;
    }

    /**
     * @brief Release an image only acquired for a discarded Win32 paint.
     */
    void Finish() noexcept override {
        if (chain_) {
            chain_->Finish();
        }
    }

private:

    /**
     * @brief Owned child that provides the Vulkan WSI surface.
     */
    HWND drawable_;

    /**
     * @brief Vulkan device and swap chain attached to the current drawable.
     */
    std::unique_ptr<VulkanSwapchain> chain_;

    /**
     * @brief Latest applied physical size.
     */
    SkISize size_ = SkISize::MakeEmpty();
};

}

/**
 * @brief Try the native Vulkan provider for the requested Win32 window.
 * @param window Live host HWND.
 * @param layered Whether the window requires premultiplied alpha.
 * @return Owned Vulkan renderer, or empty if it was unable to initialize.
 */
std::unique_ptr<Win32GpuRenderer> CreateVulkanRenderer(HWND window, bool layered) {
    auto renderer = std::make_unique<VulkanRenderer>(window, layered);
    return renderer->IsValid() ? std::move(renderer) : nullptr;
}

}
#endif
