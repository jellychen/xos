/**
 * @file context.cc
 * @brief Creates Vulkan devices and presentation surfaces from the SDK's native host handles.
 */

// Win32 WSI types are needed only here. Keep windows.h out of the other Vulkan units.
#if defined(_WIN32)
#ifndef VK_USE_PLATFORM_WIN32_KHR
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#endif

#include "context.h"
#include "scene-target.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Find an extension by its complete Vulkan ABI name.
 * @param available State currently provided by the backend or resource.
 * @param name Name of the object looked up by the operation.
 * @return True when the queried Vulkan extension is advertised.
 */
bool HasExtension(const std::vector<VkExtensionProperties>& available, const char* name) {
    return std::ranges::any_of(available, [name](const VkExtensionProperties& properties) {
        return std::strcmp(properties.extensionName, name) == 0;
    });
}

/**
 * @brief Return the host platform's native WSI extension, when supported by this build.
 * @return Required instance extension name for the selected presentation surface.
 */
const char* PlatformExtension() {
#if defined(VK_USE_PLATFORM_METAL_EXT)
    return VK_EXT_METAL_SURFACE_EXTENSION_NAME;
#elif defined(VK_USE_PLATFORM_WIN32_KHR)
    return VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
#elif defined(VK_USE_PLATFORM_ANDROID_KHR)
    return VK_KHR_ANDROID_SURFACE_EXTENSION_NAME;
#else
    return nullptr;
#endif
}

}  // namespace

/**
 * @brief Preserve the operation and Vulkan VkResult when the driver rejects an operation.
 * @param result Status returned by the Vulkan call.
 * @param operation Operation name included in the failure diagnostic.
 * @throws std::runtime_error When the Vulkan result indicates failure.
 */
void CheckVulkan(VkResult result, const char* operation) {
    if (result != VK_SUCCESS) {
        throw std::runtime_error(
            std::string{operation} + " (VkResult " + std::to_string(static_cast<int>(result)) +
            ')');
    }
}

/**
 * @brief Create a Vulkan instance without requiring a host window.
 */
VulkanContext::VulkanContext() {
    uint32_t   version          = VK_API_VERSION_1_0;
    const auto enumerateVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
        vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));
    if (enumerateVersion) {
        CheckVulkan(enumerateVersion(&version), "Querying Vulkan loader version");
    }
    if (version < VK_API_VERSION_1_1) {
        throw std::runtime_error("NXR requires a Vulkan 1.1 loader");
    }

    uint32_t count = 0;
    CheckVulkan(
        vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr),
        "Counting Vulkan instance extensions");
    std::vector<VkExtensionProperties> available(count);
    CheckVulkan(
        vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data()),
        "Enumerating Vulkan instance extensions");
    std::vector<const char*> extensions;
    const auto*              platform = PlatformExtension();
    surface_enabled_ = platform && HasExtension(available, VK_KHR_SURFACE_EXTENSION_NAME) &&
                       HasExtension(available, platform);
    if (surface_enabled_) {
        extensions.insert(extensions.end(), {VK_KHR_SURFACE_EXTENSION_NAME, platform});
    }
    VkInstanceCreateFlags flags = 0;
    if (HasExtension(available, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
    const VkApplicationInfo app{
        .sType            = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "NXR",
        .pEngineName      = "NXR",
        .apiVersion       = VK_API_VERSION_1_1,
    };
    const VkInstanceCreateInfo create{
        .sType                   = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .flags                   = flags,
        .pApplicationInfo        = &app,
        .enabledExtensionCount   = static_cast<uint32_t>(extensions.size()),
        .ppEnabledExtensionNames = extensions.data(),
    };
    CheckVulkan(vkCreateInstance(&create, nullptr, &instance_), "Creating Vulkan instance");
}

/**
 * @brief Release the logical device and instance after child resources are destroyed.
 */
VulkanContext::~VulkanContext() {
    if (device_) {
        vkDestroyDevice(device_, nullptr);
    }
    vkDestroyInstance(instance_, nullptr);
}

/**
 * @brief Select a graphics queue and create the logical device on first use.
 * @param surface Optional native Vulkan surface used to require presentation support.
 */
void VulkanContext::OpenDevice(VkSurfaceKHR surface) {
    if (device_) {
        if (surface) {
            VkBool32 present = VK_FALSE;
            CheckVulkan(
                vkGetPhysicalDeviceSurfaceSupportKHR(
                    physical_, graphics_family_, surface, &present),
                "Checking attached surface support");
            if (!swapchain_enabled_ || !present) {
                throw std::runtime_error(
                    "The Vulkan graphics queue cannot present to this surface");
            }
        }
        return;
    }
    physical_ = VK_NULL_HANDLE;

    uint32_t count = 0;
    CheckVulkan(
        vkEnumeratePhysicalDevices(instance_, &count, nullptr), "Counting Vulkan physical devices");
    std::vector<VkPhysicalDevice> devices(count);
    CheckVulkan(
        vkEnumeratePhysicalDevices(instance_, &count, devices.data()),
        "Enumerating Vulkan physical devices");
    int                      bestRank = 0;
    std::vector<const char*> enabledExtensions;
    bool                     advertisedSampleLocations = false;
    for (const auto candidate : devices) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(candidate, &properties);
        int rank = 1;
        if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) {
            rank = 2;
        } else if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            rank = 3;
        }
        if (rank <= bestRank || properties.apiVersion < VK_API_VERSION_1_1) {
            continue;
        }
        uint32_t extensionCount = 0;
        CheckVulkan(
            vkEnumerateDeviceExtensionProperties(candidate, nullptr, &extensionCount, nullptr),
            "Counting Vulkan device extensions");
        std::vector<VkExtensionProperties> extensions(extensionCount);
        CheckVulkan(
            vkEnumerateDeviceExtensionProperties(
                candidate, nullptr, &extensionCount, extensions.data()),
            "Enumerating Vulkan device extensions");
        const bool swapchain =
            surface_enabled_ && HasExtension(extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        if (surface && !swapchain) {
            continue;
        }
        uint32_t queueCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queueCount, nullptr);
        std::vector<VkQueueFamilyProperties> queues(queueCount);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queueCount, queues.data());
        for (uint32_t family = 0; family < queueCount; ++family) {
            if (!queues[family].queueCount ||
                !(queues[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
                continue;
            }
            if (surface) {
                VkBool32 present = VK_FALSE;
                CheckVulkan(
                    vkGetPhysicalDeviceSurfaceSupportKHR(candidate, family, surface, &present),
                    "Checking Vulkan queue presentation support");
                if (!present) {
                    continue;
                }
            }
            constexpr auto portability = "VK_KHR_portability_subset";
            enabledExtensions.clear();
            if (HasExtension(extensions, portability)) {
                enabledExtensions.push_back(portability);
            }
            if (swapchain) {
                enabledExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
            }
            advertisedSampleLocations =
                HasExtension(extensions, VK_EXT_SAMPLE_LOCATIONS_EXTENSION_NAME);
            physical_          = candidate;
            driver_name_       = properties.deviceName;
            graphics_family_   = family;
            swapchain_enabled_ = swapchain;
            bestRank           = rank;
            break;
        }
    }
    if (!physical_) {
        throw std::runtime_error("No Vulkan 1.1 graphics device supports the requested surface");
    }

    if (advertisedSampleLocations) {
        // The desired offsets need three fractional bits and a one-pixel grid. Also verify
        // that the chosen depth format can be used with a programmable sample pattern.
        VkPhysicalDeviceSampleLocationsPropertiesEXT locations{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLE_LOCATIONS_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 properties{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &locations};
        vkGetPhysicalDeviceProperties2(physical_, &properties);
        VkImageFormatProperties depth{};
        const auto depthStatus = vkGetPhysicalDeviceImageFormatProperties(
            physical_, VulkanSceneTarget::depth_format_, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
            VK_IMAGE_CREATE_SAMPLE_LOCATIONS_COMPATIBLE_DEPTH_BIT_EXT, &depth);
        webgl_msaa_ = (locations.sampleLocationSampleCounts & VK_SAMPLE_COUNT_4_BIT) &&
                      locations.sampleLocationSubPixelBits >= 3 &&
                      locations.maxSampleLocationGridSize.width >= 1 &&
                      locations.maxSampleLocationGridSize.height >= 1 &&
                      locations.sampleLocationCoordinateRange[0] <= 0.125f &&
                      locations.sampleLocationCoordinateRange[1] >= 0.875f &&
                      depthStatus == VK_SUCCESS && (depth.sampleCounts & VK_SAMPLE_COUNT_4_BIT);
        if (webgl_msaa_) {
            enabledExtensions.push_back(VK_EXT_SAMPLE_LOCATIONS_EXTENSION_NAME);
        }
    }

    // Wider native points are optional. Keep the original unit and quad shaders available
    // for devices that cannot write a point size greater than one.
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(physical_, &supported);
    VkPhysicalDeviceFeatures enabled{};
    enabled.largePoints = supported.largePoints;
    if (enabled.largePoints) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physical_, &properties);
        point_limits_ = {
            properties.limits.pointSizeRange[0],
            properties.limits.pointSizeRange[1],
            properties.limits.pointSizeGranularity};
    }
    constexpr float               priority = 1;
    const VkDeviceQueueCreateInfo queue{
        .sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = graphics_family_,
        .queueCount       = 1,
        .pQueuePriorities = &priority,
    };
    const VkDeviceCreateInfo create{
        .sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount    = 1,
        .pQueueCreateInfos       = &queue,
        .enabledExtensionCount   = static_cast<uint32_t>(enabledExtensions.size()),
        .ppEnabledExtensionNames = enabledExtensions.data(),
        .pEnabledFeatures        = &enabled,
    };
    CheckVulkan(
        vkCreateDevice(physical_, &create, nullptr, &device_), "Creating Vulkan logical device");
    vkGetDeviceQueue(device_, graphics_family_, 0, &graphics_queue_);
    vkGetPhysicalDeviceMemoryProperties(physical_, &memory_);
}

/**
 * @brief Create a Vulkan presentation surface from the existing host-owned native object.
 * @param surface Host surface or layer used by the renderer.
 * @return Vulkan presentation surface whose lifetime is managed by the context's caller.
 * @throws std::runtime_error If platform presentation is unavailable or Vulkan rejects surface
 * creation.
 */
VkSurfaceKHR VulkanContext::CreateSurface(const Surface& surface) const {
    if (!surface_enabled_) {
        throw std::runtime_error(
            "Native presentation extensions are unavailable in this Vulkan runtime");
    }
    VkSurfaceKHR result = VK_NULL_HANDLE;
#if defined(VK_USE_PLATFORM_METAL_EXT)
    if (surface.Kind() == SurfaceKind::APPLE_LAYER) {
        const auto create = reinterpret_cast<PFN_vkCreateMetalSurfaceEXT>(
            vkGetInstanceProcAddr(instance_, "vkCreateMetalSurfaceEXT"));
        const VkMetalSurfaceCreateInfoEXT info{
            .sType  = VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT,
            .pLayer = static_cast<const CAMetalLayer*>(surface.NativeHandle()),
        };
        CheckVulkan(create(instance_, &info, nullptr, &result), "Creating Vulkan Metal surface");
        return result;
    }
#elif defined(VK_USE_PLATFORM_WIN32_KHR)
    if (surface.Kind() == SurfaceKind::WIN32_WINDOW) {
        const auto create = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(
            vkGetInstanceProcAddr(instance_, "vkCreateWin32SurfaceKHR"));
        const VkWin32SurfaceCreateInfoKHR info{
            .sType     = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
            .hinstance = GetModuleHandleW(nullptr),
            .hwnd      = static_cast<HWND>(surface.NativeHandle()),
        };
        CheckVulkan(create(instance_, &info, nullptr, &result), "Creating Vulkan Win32 surface");
        return result;
    }
#elif defined(VK_USE_PLATFORM_ANDROID_KHR)
    if (surface.Kind() == SurfaceKind::ANDROID_WINDOW) {
        const auto create = reinterpret_cast<PFN_vkCreateAndroidSurfaceKHR>(
            vkGetInstanceProcAddr(instance_, "vkCreateAndroidSurfaceKHR"));
        const VkAndroidSurfaceCreateInfoKHR info{
            .sType  = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,
            .window = static_cast<ANativeWindow*>(surface.NativeHandle()),
        };
        CheckVulkan(create(instance_, &info, nullptr, &result), "Creating Vulkan Android surface");
        return result;
    }
#endif
    throw std::invalid_argument("Surface type is incompatible with this Vulkan build");
}

/**
 * @brief Select a memory type that satisfies the allocation's mask and requested properties.
 * @param bits Types accepted by the resource's memory requirements.
 * @param properties Required memory property flags.
 * @return Index of a memory type admitted by the bit mask and the requested property flags.
 * @throws std::runtime_error When no compatible Vulkan memory type is available.
 */
uint32_t VulkanContext::MemoryType(uint32_t bits, VkMemoryPropertyFlags properties) const {
    for (uint32_t type = 0; type < memory_.memoryTypeCount; ++type) {
        if ((bits & (uint32_t{1} << type)) != 0 &&
            (memory_.memoryTypes[type].propertyFlags & properties) == properties) {
            return type;
        }
    }
    throw std::runtime_error("No Vulkan memory type satisfies this allocation");
}

}  // namespace XOS::Nerion::Detail
