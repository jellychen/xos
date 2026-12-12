/**
 * @file vulkan-surface.cc
 * @brief Bind a host-owned OHNativeWindow to the OpenHarmony Vulkan presentation extension.
 */

#include "../presentation/vulkan-surface.h"
#include "../../adapter/backend/vulkan/context.h"

#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Advertise the optional native window extension during instance creation.
 * @return Process-lifetime span of OHOS-specific extension names.
 */
std::span<const char* const> VulkanSurfaceExtensions() noexcept {
    /*
     * Offscreen contexts can still initialize when the driver omits presentation.
     */
    static constexpr const char* kExtensions[]{VK_OHOS_SURFACE_EXTENSION_NAME};
    return kExtensions;
}

/**
 * @brief Create a presentation surface on the renderer's Vulkan instance.
 * @param instance Live instance with the OHOS native surface extension enabled.
 * @param surface Borrowed OHNativeWindow kept alive by the host through detach.
 * @return Vulkan surface owned by the rendering device.
 * @throws std::invalid_argument If the supplied handle belongs to a different window ABI.
 * @throws std::runtime_error If presentation is unavailable or surface creation fails.
 */
VkSurfaceKHR CreateVulkanSurface(VkInstance instance, const Surface& surface) {
    if (surface.Kind() != SurfaceKind::OHOS_WINDOW || !surface.NativeHandle()) {
        throw std::invalid_argument("OpenHarmony presentation requires an OHNativeWindow");
    }

    /*
     * Resolve the extension per instance. A loader may serve several drivers
     * with different presentation capabilities in the same process.
     */
    const auto create = reinterpret_cast<PFN_vkCreateSurfaceOHOS>(
        vkGetInstanceProcAddr(instance, "vkCreateSurfaceOHOS"));
    if (!create) {
        throw std::runtime_error("VK_OHOS_surface is unavailable on this device");
    }

    const VkSurfaceCreateInfoOHOS info{
        .sType  = VK_STRUCTURE_TYPE_SURFACE_CREATE_INFO_OHOS,
        .window = static_cast<OHNativeWindow*>(surface.NativeHandle()),
    };
    VkSurfaceKHR result = VK_NULL_HANDLE;
    CheckVulkan(create(instance, &info, nullptr, &result), "Creating OpenHarmony Vulkan surface");
    return result;
}

}  // namespace XOS::Nerion::Detail
