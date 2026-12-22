/**
 * @file context.cc
 * @brief Creates Vulkan devices and presentation surfaces from the SDK's native host handles.
 */

/*
 * The SDK gates the portability feature types at the first Vulkan header inclusion.
 */
#if __has_include(<vulkan/vulkan_beta.h>) && !defined(VK_ENABLE_BETA_EXTENSIONS)
#define VK_ENABLE_BETA_EXTENSIONS
#endif

#include "context.h"
#include "scene-target.h"
#include "../../../platform/presentation/vulkan-surface.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Extension name used to identify devices with optional portability blend factors.
 */
constexpr char kPortabilitySubset[] = "VK_KHR_portability_subset";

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
 * @brief Query extensions before choosing core features or enabling device-specific options.
 * @param device Physical device providing the extension list.
 * @return Extension properties advertised by the device.
 */
std::vector<VkExtensionProperties> DeviceExtensions(VkPhysicalDevice device) {
    std::uint32_t count = 0;
    CheckVulkan(vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr),
                "Counting Vulkan device extensions");
    std::vector<VkExtensionProperties> extensions(count);
    CheckVulkan(vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data()),
                "Enumerating Vulkan device extensions");
    extensions.resize(count);
    return extensions;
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
 * @brief Create an optional driver cache without making rendering depend on its allocation.
 * @param device Logical device used for all scene pipeline builds.
 * @return A cache owned by this context or a null handle for uncached compilation.
 */
static VkPipelineCache CreateSceneCache(VkDevice device) noexcept {
    const VkPipelineCacheCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
    };
    VkPipelineCache cache{};
    return vkCreatePipelineCache(device, &info, nullptr, &cache) == VK_SUCCESS
               ? cache
               : VK_NULL_HANDLE;
}

/**
 * @brief Initialize a private instance or adopt the application Vulkan device.
 * @param host Optional graphics handles supplied by the application.
 */
VulkanContext::VulkanContext(const HostGraphics& host)
    : borrowed_(host.backend_ == Backend::VULKAN) {
#if defined(_WIN32)
    /*
     * Leave ANGLE-only Windows installations independent of the optional system Vulkan loader.
     */
    LoadWindowsVulkan();
#endif
    if (borrowed_) {
        if (!host.instance_ || !host.physical_device_ || !host.device_ || !host.queue_) {
            throw std::invalid_argument(
                "Host Vulkan requires an instance, physical device, logical device and queue");
        }
        instance_        = static_cast<VkInstance>(host.instance_);
        physical_        = static_cast<VkPhysicalDevice>(host.physical_device_);
        device_          = static_cast<VkDevice>(host.device_);
        graphics_queue_  = static_cast<VkQueue>(host.queue_);
        graphics_family_ = host.queue_family_;

        /*
         * Vulkan cannot query enabled optional features on an existing VkDevice. Use the
         * portable raster path until the host explicitly negotiates those capabilities.
         */
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physical_, &properties);
        uint32_t count{};
        vkGetPhysicalDeviceQueueFamilyProperties(physical_, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(physical_, &count, families.data());
        if (properties.apiVersion < VK_API_VERSION_1_1 || graphics_family_ >= count ||
            !(families[graphics_family_].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
            throw std::invalid_argument("Host Vulkan requires a Vulkan 1.1 graphics queue");
        }
        driver_name_ = properties.deviceName;
        constant_alpha_color_blend_ = host.vulkan_constant_alpha_color_blend_ ||
            !HasExtension(DeviceExtensions(physical_), kPortabilitySubset);
        vkGetPhysicalDeviceMemoryProperties(physical_, &memory_);
        pipeline_cache_ = CreateSceneCache(device_);
        return;
    }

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
    if (HasExtension(available, VK_KHR_SURFACE_EXTENSION_NAME)) {
        /*
         * Linux can expose X11, Wayland, or both through the current Vulkan loader.
         */
        for (const auto* platform : VulkanSurfaceExtensions()) {
            if (HasExtension(available, platform)) {
                extensions.push_back(platform);
            }
        }
        surface_enabled_ = !extensions.empty();
        if (surface_enabled_) {
            extensions.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
        }
    }
    VkInstanceCreateFlags flags = 0;
    if (HasExtension(available, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
    const void* settings = nullptr;
#if defined(__APPLE__) && defined(VK_EXT_layer_settings)
    /*
     * MoltenVK can bind our fixed, bounded descriptor sets directly. Avoid
     * argument-buffer residency work on each submission. Keep this policy
     * local to the owned instance and let a host override the driver's mode.
     */
    const VkBool32 useArguments = VK_FALSE;
    const VkLayerSettingEXT binding{
        "MoltenVK",
        "MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS",
        VK_LAYER_SETTING_TYPE_BOOL32_EXT,
        1,
        &useArguments,
    };
    const VkLayerSettingsCreateInfoEXT layer{
        .sType        = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT,
        .settingCount = 1,
        .pSettings    = &binding,
    };
    if (HasExtension(available, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME) &&
        !std::getenv("MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS")) {
        extensions.push_back(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
        settings = &layer;
    }
#endif

    const VkApplicationInfo app{
        .sType            = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "NXR",
        .pEngineName      = "NXR",
        .apiVersion       = VK_API_VERSION_1_1,
    };
    const VkInstanceCreateInfo create{
        .sType                   = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pNext                   = settings,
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
    if (pipeline_cache_) {
        vkDestroyPipelineCache(device_, pipeline_cache_, nullptr);
    }

    /*
     * All external handles remain owned by the application after the last Nerion frame.
     */
    if (borrowed_) {
        return;
    }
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
    bool                     portabilityDevice = false;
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
        const auto extensions = DeviceExtensions(candidate);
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
            enabledExtensions.clear();
            portabilityDevice = HasExtension(extensions, kPortabilitySubset);
            if (portabilityDevice) {
                enabledExtensions.push_back(kPortabilitySubset);
            }
            if (swapchain) {
                enabledExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
            }
#if defined(_WIN32)
            win32_composition_ = swapchain &&
                HasExtension(extensions, "VK_KHR_external_memory_win32") &&
                HasExtension(extensions, "VK_KHR_win32_keyed_mutex");
            if (win32_composition_) {
                enabledExtensions.push_back("VK_KHR_external_memory_win32");
                enabledExtensions.push_back("VK_KHR_win32_keyed_mutex");
            }
#endif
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

    /*
     * Android API 24 links against Vulkan 1.0 symbols even on devices with a newer loader.
     */
    const auto queryProperties =
        advertisedSampleLocations
            ? reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
                  vkGetInstanceProcAddr(instance_, "vkGetPhysicalDeviceProperties2"))
            : nullptr;
    if (queryProperties) {
        // The desired offsets need three fractional bits and a one-pixel grid. Also verify
        // that the chosen depth format can be used with a programmable sample pattern.
        VkPhysicalDeviceSampleLocationsPropertiesEXT locations{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLE_LOCATIONS_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 properties{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &locations};
        queryProperties(physical_, &properties);
        VkImageFormatProperties depth{};
        const auto depthStatus = vkGetPhysicalDeviceImageFormatProperties(
            physical_, VulkanSceneTarget::depth_format_, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
            VK_IMAGE_CREATE_SAMPLE_LOCATIONS_COMPATIBLE_DEPTH_BIT_EXT, &depth);
        mirrored_msaa_ = (locations.sampleLocationSampleCounts & VK_SAMPLE_COUNT_4_BIT) &&
                      locations.sampleLocationSubPixelBits >= 3 &&
                      locations.maxSampleLocationGridSize.width >= 1 &&
                      locations.maxSampleLocationGridSize.height >= 1 &&
                      locations.sampleLocationCoordinateRange[0] <= 0.125f &&
                      locations.sampleLocationCoordinateRange[1] >= 0.875f &&
                      depthStatus == VK_SUCCESS && (depth.sampleCounts & VK_SAMPLE_COUNT_4_BIT);
        if (mirrored_msaa_) {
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
    const void* optionalFeatures = nullptr;
    constant_alpha_color_blend_ = !portabilityDevice;
#if defined(VK_KHR_portability_subset)
    VkPhysicalDevicePortabilitySubsetFeaturesKHR portabilityFeatures{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PORTABILITY_SUBSET_FEATURES_KHR};

    /*
     * Core devices support the blend factors directly. Portability devices must advertise
     * and enable the feature before a graphics pipeline can consume it.
     */
    if (portabilityDevice) {
        const auto query = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
            vkGetInstanceProcAddr(instance_, "vkGetPhysicalDeviceFeatures2"));
        if (query) {
            VkPhysicalDevicePortabilitySubsetFeaturesKHR available{
                .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PORTABILITY_SUBSET_FEATURES_KHR};
            VkPhysicalDeviceFeatures2 features{
                .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &available};
            query(physical_, &features);
            if (available.constantAlphaColorBlendFactors) {
                portabilityFeatures.constantAlphaColorBlendFactors = VK_TRUE;
                optionalFeatures = &portabilityFeatures;
                constant_alpha_color_blend_ = true;
            }
        }
    }
#endif
    constexpr float               priority = 1;
    const VkDeviceQueueCreateInfo queue{
        .sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = graphics_family_,
        .queueCount       = 1,
        .pQueuePriorities = &priority,
    };
    const VkDeviceCreateInfo create{
        .sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext                   = optionalFeatures,
        .queueCreateInfoCount    = 1,
        .pQueueCreateInfos       = &queue,
        .enabledExtensionCount   = static_cast<uint32_t>(enabledExtensions.size()),
        .ppEnabledExtensionNames = enabledExtensions.data(),
        .pEnabledFeatures        = &enabled,
    };
    CheckVulkan(
        vkCreateDevice(physical_, &create, nullptr, &device_), "Creating Vulkan logical device");
    pipeline_cache_ = CreateSceneCache(device_);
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
    return CreateVulkanSurface(instance_, surface);
}

/**
 * @brief Select a memory type that satisfies the allocation's mask and requested properties.
 * @param bits Types accepted by the resource's memory requirements.
 * @param properties Required memory property flags.
 * @return Index of a memory type admitted by the bit mask and the requested property flags.
 * @throws std::runtime_error When no compatible Vulkan memory type is available.
 */
uint32_t VulkanContext::MemoryType(uint32_t bits, VkMemoryPropertyFlags properties) const {
    const auto type = FindMemoryType(bits, properties);
    if (type == UINT32_MAX) {
        throw std::runtime_error("No Vulkan memory type satisfies this allocation");
    }
    return type;
}

uint32_t VulkanContext::FindMemoryType(
    uint32_t bits, VkMemoryPropertyFlags properties) const noexcept {
    for (uint32_t type = 0; type < memory_.memoryTypeCount; ++type) {
        if ((bits & (uint32_t{1} << type)) != 0 &&
            (memory_.memoryTypes[type].propertyFlags & properties) == properties) {
            return type;
        }
    }
    return UINT32_MAX;
}

bool VulkanContext::ReserveMappedGeometry(uint32_t type, VkDeviceSize bytes) const noexcept {
    // Leave room for the driver and the host, even when the renderer borrows a device.
    const auto heap = memory_.memoryTypes[type].heapIndex;
    const auto limit = std::min<VkDeviceSize>(memory_.memoryHeaps[heap].size / 4, 256ull << 20);
    auto used = mapped_geometry_.load(std::memory_order_relaxed);
    while (used <= limit && bytes <= limit - used) {
        if (mapped_geometry_.compare_exchange_weak(
                used, used + bytes, std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}

}  // namespace XOS::Nerion::Detail
