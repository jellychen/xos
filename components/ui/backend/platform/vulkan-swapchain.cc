/**
 * @file vulkan-swapchain.cc
 * @brief Presents Skia frames into Vulkan WSI images without CPU readback.
 */

#include "../../renderer/nerion-host.h"

#include "vulkan-swapchain.h"

#if defined(NXR_UI_VULKAN)
#if defined(XOS_UI_VIDEO_VULKAN)
#include "video/vulkan-video-importer.h"
#endif

#include "include/core/SkColorSpace.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSemaphore.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkDirectContext.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
#include "include/gpu/vk/VulkanBackendContext.h"
#include "include/gpu/vk/VulkanExtensions.h"

#if __has_include("include/core/SkMilestone.h")
#include "include/core/SkMilestone.h"
#endif
#if defined(SK_MILESTONE) && SK_MILESTONE >= 159
#include "vulkan-memory-allocator.h"
#endif

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <vector>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Queue and surface operations resolved directly from the selected Vulkan loader.
 */
#define NXR_VK_INSTANCE_COMMANDS(X)                                                            \
    X(destroy_instance_, DestroyInstance)                                                      \
    X(destroy_surface_khr_, DestroySurfaceKHR)                                                 \
    X(enumerate_physical_devices_, EnumeratePhysicalDevices)                                   \
    X(get_physical_device_properties_, GetPhysicalDeviceProperties)                            \
    X(get_physical_device_queue_family_properties_, GetPhysicalDeviceQueueFamilyProperties)    \
    X(get_physical_device_surface_support_khr_, GetPhysicalDeviceSurfaceSupportKHR)            \
    X(get_physical_device_surface_capabilities_khr_, GetPhysicalDeviceSurfaceCapabilitiesKHR)  \
    X(get_physical_device_surface_formats_khr_, GetPhysicalDeviceSurfaceFormatsKHR)            \
    X(get_physical_device_surface_present_modes_khr_, GetPhysicalDeviceSurfacePresentModesKHR) \
    X(create_device_, CreateDevice)                                                            \
    X(get_device_proc_addr_, GetDeviceProcAddr)

/**
 * @brief Swap-chain and synchronization operations resolved from the selected graphics device.
 */
#define NXR_VK_DEVICE_COMMANDS(X)                       \
    X(destroy_device_, DestroyDevice)                   \
    X(get_device_queue_, GetDeviceQueue)                \
    X(device_wait_idle_, DeviceWaitIdle)                \
    X(create_swapchain_khr_, CreateSwapchainKHR)        \
    X(destroy_swapchain_khr_, DestroySwapchainKHR)      \
    X(get_swapchain_images_khr_, GetSwapchainImagesKHR) \
    X(create_semaphore_, CreateSemaphore)               \
    X(destroy_semaphore_, DestroySemaphore)             \
    X(acquire_next_image_khr_, AcquireNextImageKHR)     \
    X(queue_submit_, QueueSubmit)                       \
    X(queue_present_khr_, QueuePresentKHR)

/**
 * @brief Load the system Vulkan implementation without a static import dependency.
 * @return Native module handle, or null when Vulkan is unavailable.
 */
void* OpenVulkan() noexcept {
#if defined(_WIN32)
    return LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
#else
    return dlopen("libvulkan.so.1", RTLD_LOCAL | RTLD_NOW);
#endif
}

/**
 * @brief Resolve the loader entry point before creating the instance.
 * @param library Owned system Vulkan module.
 * @return Procedure address accepted by WSI and Ganesh.
 */
PFN_vkGetInstanceProcAddr ResolveVulkan(void* library) noexcept {
#if defined(_WIN32)
    return reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        GetProcAddress(static_cast<HMODULE>(library), "vkGetInstanceProcAddr"));
#else
    return reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(library, "vkGetInstanceProcAddr"));
#endif
}

/**
 * @brief Prefer nonblocking presentation modes when the window system supports them.
 * @param modes Present modes reported for the same device and native surface.
 * @return Mailbox, immediate or the mandatory FIFO fallback.
 */
VkPresentModeKHR ChoosePresentMode(const std::vector<VkPresentModeKHR>& modes) {
    for (const auto candidate : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR}) {
        if (std::ranges::find(modes, candidate) != modes.end()) {
            return candidate;
        }
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

}

/**
 * @brief Owns Vulkan device objects and Skia images associated with one native WSI surface.
 */
struct VulkanSwapchain::State {
    /**
     * @brief Owned system loader module.
     */
    void* library_ = nullptr;

    /**
     * @brief Core loader used to resolve instance commands and build the Skia context.
     */
    PFN_vkGetInstanceProcAddr get_instance_proc_ = nullptr;

    /**
     * @brief Instance and device dispatch table loaded for this swap chain.
     */
#define NXR_VK_DEFINE(member, name) PFN_vk##name member = nullptr;
    NXR_VK_INSTANCE_COMMANDS(NXR_VK_DEFINE)
    NXR_VK_DEVICE_COMMANDS(NXR_VK_DEFINE)
#undef NXR_VK_DEFINE

    /**
     * @brief Vulkan 1.1 instance supporting the platform window system.
     */
    VkInstance instance_ = VK_NULL_HANDLE;

    /**
     * @brief Native Win32, Wayland or X11 presentation surface.
     */
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;

    /**
     * @brief Hardware device selected for both graphics and WSI.
     */
    VkPhysicalDevice physical_ = VK_NULL_HANDLE;

    /**
     * @brief Owned logical device containing the present queue.
     */
    VkDevice device_ = VK_NULL_HANDLE;

    /**
     * @brief Queue family supporting graphics and presentation to this window.
     */
    std::uint32_t queue_family_ = 0;

    /**
     * @brief Queue shared with Skia so image transitions and presentation remain ordered.
     */
    VkQueue queue_ = VK_NULL_HANDLE;

    /**
     * @brief Window swap chain whose images belong to the WSI driver.
     */
    VkSwapchainKHR chain_ = VK_NULL_HANDLE;

    /**
     * @brief Physical dimensions of current swap chain images.
     */
    VkExtent2D extent_{};

    /**
     * @brief Vulkan-backed Ganesh context used by the frame and tile cache.
     */
    sk_sp<GrDirectContext> context_;
#if defined(XOS_UI_VIDEO_VULKAN)
    /**
     * @brief Decoder resources tied to this device.
     */
    std::unique_ptr<VulkanVideoImporter> video_;
#endif

#if defined(XOS_UI_HAS_NERION)
    /**
     * @brief Embedded scene producer, retired before the native device and its window.
     */
    std::unique_ptr<NerionHost> nerion_;
#endif

    /**
     * @brief Wrapped swap chain images indexed by the driver's acquisition result.
     */
    std::vector<sk_sp<SkSurface>> frames_;

    /**
     * @brief Present-wait semaphores reused only after acquiring the same image again.
     */
    std::vector<VkSemaphore> ready_to_present_;

    /**
     * @brief Image held by the current paint until present or cancellation.
     */
    std::optional<std::uint32_t> acquired_;

    /**
     * @brief Whether presentation must preserve premultiplied client alpha.
     */
    bool alpha_ = false;

    /**
     * @brief Whether the current native surface needs its swap chain recreated.
     */
    bool recreate_ = false;

    /**
     * @brief Whether initialization succeeded and the current device is usable.
     */
    bool valid_ = false;

    /**
     * @brief Resolve Vulkan, enable WSI and initialize Ganesh on a hardware queue.
     * @param platformExtension Required window-system instance extension.
     * @param createSurface Function creating the native Vulkan surface.
     * @return True when the GPU can draw and present to the underlying native window.
     */
    bool Initialize(const char* platformExtension, const SurfaceFactory& createSurface) {
        library_           = OpenVulkan();
        get_instance_proc_ = library_ ? ResolveVulkan(library_) : nullptr;
        if (!get_instance_proc_) {
            return false;
        }
        const auto createInstance = reinterpret_cast<PFN_vkCreateInstance>(
            get_instance_proc_(VK_NULL_HANDLE, "vkCreateInstance"));
        const std::array  instanceExtensions{VK_KHR_SURFACE_EXTENSION_NAME, platformExtension};
        VkApplicationInfo app{};
        app.sType      = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        app.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo info{};
        info.sType                   = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        info.pApplicationInfo        = &app;
        info.enabledExtensionCount   = static_cast<std::uint32_t>(instanceExtensions.size());
        info.ppEnabledExtensionNames = instanceExtensions.data();
        if (!createInstance || createInstance(&info, nullptr, &instance_) != VK_SUCCESS) {
            return false;
        }
#define NXR_VK_LOAD(member, name)                                                       \
    member = reinterpret_cast<PFN_vk##name>(get_instance_proc_(instance_, "vk" #name)); \
    if (!member) {                                                                      \
        return false;                                                                   \
    }
        NXR_VK_INSTANCE_COMMANDS(NXR_VK_LOAD)
#undef NXR_VK_LOAD
        surface_            = createSurface(instance_, get_instance_proc_);
        std::uint32_t count = 0;
        if (!surface_ || enumerate_physical_devices_(instance_, &count, nullptr) != VK_SUCCESS ||
            !count) {
            return false;
        }
        std::vector<VkPhysicalDevice> devices(count);
        if (enumerate_physical_devices_(instance_, &count, devices.data()) != VK_SUCCESS) {
            return false;
        }
        std::vector<const char*> deviceExtensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
        devices.resize(count);
        for (const auto physical : devices) {
#if defined(XOS_UI_VIDEO_VULKAN)
            if (VulkanVideoImporter::Enable(
                    instance_, get_instance_proc_, physical, deviceExtensions)) {
                if (InitializeDevice(physical, deviceExtensions)) {
                    break;
                }

                /*
                 * Optional video features must never disqualify a working presentation device.
                 */
                deviceExtensions.resize(1);
            }
#endif
            if (InitializeDevice(physical, deviceExtensions)) {
                break;
            }
        }
        if (!device_) {
            return false;
        }
#define NXR_VK_LOAD(member, name)                                                        \
    member = reinterpret_cast<PFN_vk##name>(get_device_proc_addr_(device_, "vk" #name)); \
    if (!member) {                                                                       \
        return false;                                                                    \
    }
        NXR_VK_DEVICE_COMMANDS(NXR_VK_LOAD)
#undef NXR_VK_LOAD
        get_device_queue_(device_, queue_family_, 0, &queue_);
        skgpu::VulkanBackendContext native;
        native.fInstance           = instance_;
        native.fPhysicalDevice     = physical_;
        native.fDevice             = device_;
        native.fQueue              = queue_;
        native.fGraphicsQueueIndex = queue_family_;
        native.fMaxAPIVersion      = VK_API_VERSION_1_1;
        native.fGetProc = [this](const char* name, VkInstance instance, VkDevice device) {
            return device ? get_device_proc_addr_(device, name)
                          : get_instance_proc_(instance, name);
        };
#if defined(SK_MILESTONE) && SK_MILESTONE >= 159
        native.fMemoryAllocator = VulkanMemoryAllocator::Make(native);
        if (!native.fMemoryAllocator) {
            return false;
        }
#endif
        skgpu::VulkanExtensions extensions;
        extensions.init(
            native.fGetProc,
            instance_,
            physical_,
            static_cast<std::uint32_t>(instanceExtensions.size()),
            instanceExtensions.data(),
            static_cast<std::uint32_t>(deviceExtensions.size()),
            deviceExtensions.data());
        native.fVkExtensions = &extensions;
        context_             = GrDirectContexts::MakeVulkan(native);
#if defined(XOS_UI_VIDEO_VULKAN)
        if (context_ && deviceExtensions.size() > 1) {
            video_ = std::make_unique<VulkanVideoImporter>(
                *context_,
                instance_,
                physical_,
                device_,
                get_instance_proc_,
                get_device_proc_addr_);
        }
#endif
#if defined(XOS_UI_HAS_NERION)
        if (context_) {
            nerion_ = std::make_unique<NerionHost>(
                *context_,
                Nerion::IsolatedOptions{
                    .host_ = Nerion::HostGraphics::Vulkan(
                        instance_, physical_, device_, queue_, queue_family_)});
        }
#endif
        return static_cast<bool>(context_);
    }

    /**
     * @brief Find a hardware adapter and one queue family supporting both graphics and present.
     * @param physical Candidate physical device.
     * @param extensions List containing the required swap-chain device extension.
     * @return True when a logical device was created.
     */
    bool InitializeDevice(VkPhysicalDevice physical, const std::vector<const char*>& extensions) {
        VkPhysicalDeviceProperties properties{};
        VkSurfaceCapabilitiesKHR   capabilities{};
        get_physical_device_properties_(physical, &properties);
        if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ||
            properties.apiVersion < VK_API_VERSION_1_1 ||
            get_physical_device_surface_capabilities_khr_(physical, surface_, &capabilities) !=
                VK_SUCCESS ||
            !(capabilities.supportedCompositeAlpha & CompositeAlpha()) ||
            !(capabilities.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
            return false;
        }
        std::uint32_t count = 0;
        get_physical_device_queue_family_properties_(physical, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        get_physical_device_queue_family_properties_(physical, &count, families.data());
        for (std::uint32_t index = 0; index < count; ++index) {
            VkBool32 present = false;
            if (!(families[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) ||
                !families[index].queueCount ||
                get_physical_device_surface_support_khr_(physical, index, surface_, &present) !=
                    VK_SUCCESS ||
                !present) {
                continue;
            }
            const float             priority = 1.f;
            VkDeviceQueueCreateInfo queueInfo{};
            queueInfo.sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
            queueInfo.queueFamilyIndex = index;
            queueInfo.queueCount       = 1;
            queueInfo.pQueuePriorities = &priority;
            VkDeviceCreateInfo info{};
            info.sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
            info.queueCreateInfoCount    = 1;
            info.pQueueCreateInfos       = &queueInfo;
            info.enabledExtensionCount   = static_cast<std::uint32_t>(extensions.size());
            info.ppEnabledExtensionNames = extensions.data();
            VkDevice device              = VK_NULL_HANDLE;
            if (create_device_(physical, &info, nullptr, &device) == VK_SUCCESS) {
                device_       = device;
                physical_     = physical;
                queue_family_ = index;
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Select the alpha contract required by the native client.
     * @return Premultiplied or opaque window composition.
     */
    VkCompositeAlphaFlagBitsKHR CompositeAlpha() const noexcept {
        return alpha_ ? VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR
                      : VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    }

    /**
     * @brief Drain GPU submissions and release the current WSI images.
     */
    void ReleaseChain() noexcept {
        if (!chain_) {
            return;
        }
        context_->flushAndSubmit();
        device_wait_idle_(device_);
        frames_.clear();
        for (const auto semaphore : ready_to_present_) {
            if (semaphore) {
                destroy_semaphore_(device_, semaphore, nullptr);
            }
        }
        ready_to_present_.clear();
        destroy_swapchain_khr_(device_, chain_, nullptr);
        chain_ = VK_NULL_HANDLE;
        acquired_.reset();
        extent_ = {};
    }

    /**
     * @brief Replace the swap chain and wrap its native images at the new size.
     * @param width Physical client width.
     * @param height Physical client height.
     * @return True when the new images are ready to acquire.
     */
    bool BuildChain(std::uint32_t width, std::uint32_t height) {
        ReleaseChain();
        VkSurfaceCapabilitiesKHR caps{};
        if (get_physical_device_surface_capabilities_khr_(physical_, surface_, &caps) !=
            VK_SUCCESS) {
            valid_ = false;
            return false;
        }
        if (caps.currentExtent.width != std::numeric_limits<std::uint32_t>::max() &&
            (caps.currentExtent.width != width || caps.currentExtent.height != height)) {
            return false;
        }
        if (width < caps.minImageExtent.width || width > caps.maxImageExtent.width ||
            height < caps.minImageExtent.height || height > caps.maxImageExtent.height) {
            valid_ = false;
            return false;
        }
        std::uint32_t count = 0;
        if (get_physical_device_surface_formats_khr_(physical_, surface_, &count, nullptr) !=
                VK_SUCCESS ||
            !count) {
            valid_ = false;
            return false;
        }
        std::vector<VkSurfaceFormatKHR> formats(count);
        if (get_physical_device_surface_formats_khr_(physical_, surface_, &count, formats.data()) !=
            VK_SUCCESS) {
            valid_ = false;
            return false;
        }
        formats.resize(count);
        const auto format = std::ranges::find_if(formats, [](const auto& option) {
            return (option.format == VK_FORMAT_B8G8R8A8_UNORM ||
                    option.format == VK_FORMAT_R8G8B8A8_UNORM ||
                    option.format == VK_FORMAT_UNDEFINED) &&
                   option.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        });
        if (format == formats.end() || !(caps.supportedCompositeAlpha & CompositeAlpha())) {
            valid_ = false;
            return false;
        }
        count = 0;
        std::vector<VkPresentModeKHR> modes;
        if (get_physical_device_surface_present_modes_khr_(physical_, surface_, &count, nullptr) ==
            VK_SUCCESS) {
            modes.resize(count);
            if (get_physical_device_surface_present_modes_khr_(
                    physical_, surface_, &count, modes.data()) != VK_SUCCESS) {
                modes.clear();
            }
        }
        VkSwapchainCreateInfoKHR info{};
        info.sType         = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        info.surface       = surface_;
        info.minImageCount = std::max<std::uint32_t>(2, caps.minImageCount);
        if (caps.maxImageCount) {
            info.minImageCount = std::min(caps.maxImageCount, info.minImageCount);
        }
        info.imageFormat =
            format->format == VK_FORMAT_UNDEFINED ? VK_FORMAT_B8G8R8A8_UNORM : format->format;
        info.imageColorSpace  = format->colorSpace;
        info.imageExtent      = {width, height};
        info.imageArrayLayers = 1;
        info.imageUsage       = caps.supportedUsageFlags &
                          (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                           VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.preTransform     = caps.currentTransform;
        info.compositeAlpha   = CompositeAlpha();
        info.presentMode      = ChoosePresentMode(modes);
        info.clipped          = VK_TRUE;
        VkSwapchainKHR chain  = VK_NULL_HANDLE;
        const auto     result = create_swapchain_khr_(device_, &info, nullptr, &chain);
        if (result != VK_SUCCESS) {
            valid_ = result == VK_ERROR_OUT_OF_DATE_KHR;
            return false;
        }
        chain_    = chain;
        extent_   = info.imageExtent;
        recreate_ = false;
        valid_    = WrapImages(info);
        return valid_;
    }

    /**
     * @brief Wrap each back buffer and allocate a semaphore owned by that image index.
     * @param info Swap chain geometry and format selected from the native capabilities.
     * @return True when the entire chain can be drawn by Ganesh.
     */
    bool WrapImages(const VkSwapchainCreateInfoKHR& info) {
        std::uint32_t count = 0;
        if (get_swapchain_images_khr_(device_, chain_, &count, nullptr) != VK_SUCCESS || !count) {
            return false;
        }
        std::vector<VkImage> images(count);
        if (get_swapchain_images_khr_(device_, chain_, &count, images.data()) != VK_SUCCESS) {
            return false;
        }
        frames_.resize(count);
        ready_to_present_.resize(count);
        const auto color = info.imageFormat == VK_FORMAT_B8G8R8A8_UNORM ? kBGRA_8888_SkColorType
                                                                        : kRGBA_8888_SkColorType;
        for (std::uint32_t index = 0; index < count; ++index) {
            GrVkImageInfo image;
            image.fImage              = images[index];
            image.fFormat             = info.imageFormat;
            image.fImageUsageFlags    = info.imageUsage;
            image.fLevelCount         = 1;
            image.fCurrentQueueFamily = queue_family_;
            const auto target         = GrBackendRenderTargets::MakeVk(
                static_cast<int>(extent_.width), static_cast<int>(extent_.height), image);
            frames_[index] = SkSurfaces::WrapBackendRenderTarget(
                context_.get(),
                target,
                kTopLeft_GrSurfaceOrigin,
                color,
                SkColorSpace::MakeSRGB(),
                nullptr);
            VkSemaphoreCreateInfo semaphore{};
            semaphore.sType   = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
            VkSemaphore ready = VK_NULL_HANDLE;
            if (!frames_[index] ||
                create_semaphore_(device_, &semaphore, nullptr, &ready) != VK_SUCCESS) {
                return false;
            }
            ready_to_present_[index] = ready;
        }
        return true;
    }

    /**
     * @brief Tear down progressively initialized Vulkan objects in dependency order.
     */
    ~State() {
#if defined(XOS_UI_HAS_NERION)
        nerion_.reset();
#endif
        ReleaseChain();
#if defined(XOS_UI_VIDEO_VULKAN)
        if (video_) {
            video_->Collect(true);
            context_->flushAndSubmit(GrSyncCpu::kYes);
        }
#endif
        if (context_) {
            context_->releaseResourcesAndAbandonContext();
#if defined(XOS_UI_VIDEO_VULKAN)
            video_.reset();
#endif
            context_.reset();
        }
        if (device_ && destroy_device_) {
            destroy_device_(device_, nullptr);
        }
        if (surface_) {
            destroy_surface_khr_(instance_, surface_, nullptr);
        }
        if (instance_ && destroy_instance_) {
            destroy_instance_(instance_, nullptr);
        }
        if (library_) {
#if defined(_WIN32)
            FreeLibrary(static_cast<HMODULE>(library_));
#else
            dlclose(library_);
#endif
        }
    }
};

#undef NXR_VK_INSTANCE_COMMANDS
#undef NXR_VK_DEVICE_COMMANDS

/**
 * @brief Create a native GPU rendering context for one window-system surface.
 * @param platformExtension Required Vulkan WSI extension.
 * @param createSurface Native surface factory.
 * @param alpha Whether only a premultiplied swap chain is acceptable.
 */
VulkanSwapchain::VulkanSwapchain(
    const char*           platformExtension,
    const SurfaceFactory& createSurface,
    bool                  alpha)
    : state_(std::make_unique<State>()) {
    state_->alpha_ = alpha;
    state_->valid_ = state_->Initialize(platformExtension, createSurface);
}

/**
 * @brief Retire the Vulkan swap chain and loader resources.
 */
VulkanSwapchain::~VulkanSwapchain() = default;

/**
 * @brief Check whether this native renderer can still present.
 * @return True while its Vulkan graphics device remains usable.
 */
bool VulkanSwapchain::IsValid() const noexcept {
    return state_->valid_;
}

/**
 * @brief Acquire an image and hand its availability semaphore to Ganesh.
 * @param metrics Physical dimensions of the native window.
 * @return GPU surface or empty if this frame cannot be acquired.
 */
sk_sp<SkSurface> VulkanSwapchain::Acquire(WindowMetrics metrics) {
    auto& state = *state_;
    if (!IsValid() || metrics.pixel_width_ <= 0 || metrics.pixel_height_ <= 0) {
        return {};
    }
    const auto width  = static_cast<std::uint32_t>(metrics.pixel_width_);
    const auto height = static_cast<std::uint32_t>(metrics.pixel_height_);
    if ((!state.chain_ || state.recreate_ || state.extent_.width != width ||
         state.extent_.height != height) &&
        !state.BuildChain(width, height)) {
        return {};
    }
    VkSemaphoreCreateInfo info{};
    info.sType            = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkSemaphore available = VK_NULL_HANDLE;
    if (state.create_semaphore_(state.device_, &info, nullptr, &available) != VK_SUCCESS) {
        state.valid_ = false;
        return {};
    }
    std::uint32_t index  = 0;
    const auto    result = state.acquire_next_image_khr_(
        state.device_, state.chain_, 0, available, VK_NULL_HANDLE, &index);
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        state.destroy_semaphore_(state.device_, available, nullptr);
        state.recreate_ = result == VK_ERROR_OUT_OF_DATE_KHR;
        state.valid_    = state.recreate_ || result == VK_NOT_READY || result == VK_TIMEOUT;
        return {};
    }
    state.acquired_ = index;
#if defined(XOS_UI_VIDEO_VULKAN)
    if (state.video_) {
        state.video_->Collect();
    }
#endif
    const auto semaphore = GrBackendSemaphores::MakeVk(available);
    if (!state.frames_[index]->wait(1, &semaphore)) {
        /*
         * Drain the WSI signal before destroying a semaphore that Ganesh did not accept.
         */
        const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        VkSubmitInfo               wait{};
        wait.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        wait.waitSemaphoreCount = 1;
        wait.pWaitSemaphores    = &available;
        wait.pWaitDstStageMask  = &stage;
        state.queue_submit_(state.queue_, 1, &wait, VK_NULL_HANDLE);
        state.device_wait_idle_(state.device_);
        state.destroy_semaphore_(state.device_, available, nullptr);
        state.valid_ = false;
        return {};
    }
    return state.frames_[index];
}

/**
 * @brief Transition the acquired image to present layout and submit its semaphore and buffer.
 * @param frame Current drawing target.
 * @return True after the window system queues presentation.
 */
bool VulkanSwapchain::Present(SkSurface& frame) {
    auto& state = *state_;
    if (!state.acquired_ || state.frames_[*state.acquired_].get() != &frame ||
        state.extent_.width != static_cast<std::uint32_t>(frame.width()) ||
        state.extent_.height != static_cast<std::uint32_t>(frame.height())) {
        return false;
    }
    const auto  index     = *state.acquired_;
    auto        semaphore = GrBackendSemaphores::MakeVk(state.ready_to_present_[index]);
    GrFlushInfo flush;
    flush.fNumSemaphores    = 1;
    flush.fSignalSemaphores = &semaphore;
    if (state.context_->flush(&frame, SkSurfaces::BackendSurfaceAccess::kPresent, flush) !=
            GrSemaphoresSubmitted::kYes ||
        !state.context_->submit()) {
        state.valid_ = false;
        return false;
    }
    VkPresentInfoKHR present{};
    present.sType              = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores    = &state.ready_to_present_[index];
    present.swapchainCount     = 1;
    present.pSwapchains        = &state.chain_;
    present.pImageIndices      = &index;
    const auto result          = state.queue_present_khr_(state.queue_, &present);
    state.acquired_.reset();
    state.recreate_ = result == VK_ERROR_OUT_OF_DATE_KHR;
    state.valid_    = result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR || state.recreate_;
    return result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR;
}

/**
 * @brief Drop the prior swap chain when painting ended without presenting the acquired image.
 */
void VulkanSwapchain::Finish() noexcept {
    if (state_->acquired_) {
        state_->ReleaseChain();
    }
}

}
#endif
