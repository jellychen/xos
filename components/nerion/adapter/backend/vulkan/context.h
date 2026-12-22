/**
 * @file context.h
 * @brief Vulkan instance, device and graphics queue shared by the Vulkan backend.
 */

#ifndef NXR_ADAPTER_VULKAN_CONTEXT_H
#define NXR_ADAPTER_VULKAN_CONTEXT_H

#include "../../../host-graphics.h"
#include "../../../platform/surface.h"
#include "../../point-raster-limits.h"

#include <atomic>
#include <string>
#include <string_view>

#include <vulkan/vulkan.h>

#if defined(_WIN32)
#include "../../../platform/windows/vulkan-loader.h"
#endif

namespace XOS::Nerion::Detail {

/**
 * @brief Owns the native Vulkan device and loads host-specific surface creation on demand.
 */
class VulkanContext final {
public:

    /**
     * @brief Create a Vulkan instance or borrow a matching host graphics device.
     * @param host Optional host Vulkan handles.
     */
    explicit VulkanContext(const HostGraphics& host = {});

    /**
     * @brief Release the logical device and instance after child resources are destroyed.
     */
    ~VulkanContext();

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanContext(const VulkanContext&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanContext& operator=(const VulkanContext&) = delete;

    /**
     * @brief Select a graphics queue and create the logical device on first use.
     * @param surface Optional native Vulkan surface used to require presentation support.
     */
    void OpenDevice(VkSurfaceKHR surface = VK_NULL_HANDLE);

    /**
     * @brief Create a Vulkan presentation surface from the existing host-owned native object.
     */
    [[nodiscard]] VkSurfaceKHR CreateSurface(const Surface& surface) const;

    /**
     * @brief Select a memory type that satisfies the allocation's mask and requested properties.
     * @param bits Types accepted by the resource's memory requirements.
     * @param properties Required memory property flags.
     */
    [[nodiscard]] uint32_t MemoryType(uint32_t bits, VkMemoryPropertyFlags properties) const;

    /** Return UINT32_MAX when an optional memory class is not exposed by this driver. */
    [[nodiscard]] uint32_t FindMemoryType(uint32_t bits, VkMemoryPropertyFlags properties) const noexcept;

    /** Bound persistent geometry in the CPU-visible device heap, which may be a small BAR. */
    [[nodiscard]] bool ReserveMappedGeometry(uint32_t type, VkDeviceSize bytes) const noexcept;
    void ReleaseMappedGeometry(VkDeviceSize bytes) const noexcept {
        mapped_geometry_.fetch_sub(bytes, std::memory_order_relaxed);
    }

    /**
     * @brief Read the properties of a memory type selected by MemoryType().
     * @param index Allocation's compatible memory type index.
     * @return Property flags from the physical device's cached memory topology.
     */
    [[nodiscard]] VkMemoryPropertyFlags MemoryFlags(uint32_t index) const noexcept {
        return memory_.memoryTypes[index].propertyFlags;
    }

    /**
     * @brief Borrow the name of the selected physical device after OpenDevice().
     */
    [[nodiscard]] std::string_view DriverName() const noexcept {
        return driver_name_;
    }

    /**
     * @brief Return enabled native point sizes, with a unit range when largePoints is unavailable.
     */
    [[nodiscard]] PointRasterLimits PointLimits() const noexcept {
        return point_limits_;
    }

    /**
     * @brief Report whether this context shares the application's device and graphics queue.
     * @return True when the caller retains ownership of Vulkan handles.
     */
    [[nodiscard]] bool IsBorrowed() const noexcept {
        return borrowed_;
    }

    /**
     * @brief Return whether four portable canvas sample locations are enabled on this device.
     */
    [[nodiscard]] bool SupportsMirroredMsaa() const noexcept {
        return mirrored_msaa_;
    }

    /**
     * @brief Report whether the RGB blend equation can read the native constant alpha.
     * @return True for core Vulkan or when a portability device enabled the feature.
     */
    [[nodiscard]] bool SupportsConstantAlphaColorBlend() const noexcept {
        return constant_alpha_color_blend_;
    }

    /**
     * @brief Instance from which this device and any presentation surfaces are created.
     */
    VkInstance instance_{VK_NULL_HANDLE};

    /**
     * @brief Selected device supporting the renderer's graphics operations.
     */
    VkPhysicalDevice physical_{VK_NULL_HANDLE};

    /**
     * @brief Logical device owning shaders, buffers, images, and synchronization objects.
     */
    VkDevice device_{VK_NULL_HANDLE};

    /**
     * @brief Share driver compilation results across mesh and shadow variants on this device.
     */
    VkPipelineCache pipeline_cache_{VK_NULL_HANDLE};

    /**
     * @brief Queue shared by graphics, copy and presentation commands.
     */
    VkQueue graphics_queue_{VK_NULL_HANDLE};

    /**
     * @brief Queue family used to create command pools for the device.
     */
    uint32_t graphics_family_{};
#if defined(_WIN32)
    // Optional Win32 composition interop, enabled only on our own logical device.
    bool win32_composition_{};
#endif

private:

    /**
     * @brief Device name advertised by the selected Vulkan implementation.
     */
    std::string driver_name_;

    /**
     * @brief Copy of the selected device's memory-type table.
     */
    VkPhysicalDeviceMemoryProperties memory_{};
    mutable std::atomic<VkDeviceSize> mapped_geometry_{};

    /**
     * @brief Diameter and size step supported by the enabled Vulkan point feature.
     */
    PointRasterLimits point_limits_;

    /**
     * @brief Whether this instance enabled the native platform's WSI extensions.
     */
    bool surface_enabled_{};

    /**
     * @brief The host retains ownership of every imported native Vulkan handle.
     */
    bool borrowed_{};

    /**
     * @brief Whether the chosen device enabled swapchain operations.
     */
    bool swapchain_enabled_{};

    /**
     * @brief Whether custom four-sample locations and compatible depth images are supported.
     */
    bool mirrored_msaa_{};

    /**
     * @brief Native RGB blend factors can consume constant alpha on this logical device.
     */
    bool constant_alpha_color_blend_{};
};

/**
 * @brief Preserve the operation and Vulkan VkResult when the driver rejects an operation.
 */
void CheckVulkan(VkResult result, const char* operation);

}  // namespace XOS::Nerion::Detail
#endif
