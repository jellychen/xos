/**
 * @file vulkan-video-importer.cc
 * @brief Import Linux DMA-BUF planes or an immutable Windows NT image into Ganesh.
 */

#include "vulkan-video-importer.h"
#include "common/functional/scope-exit.h"

#include "include/gpu/ganesh/GrYUVABackendTextures.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
#include "include/gpu/vk/VulkanMutableTextureState.h"

#if defined(_WIN32)
#include <windows.h>
#include <vulkan/vulkan_win32.h>
#else
#include <components/av/video/linux/dma-buf-plane.h>
#include <fcntl.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <bit>
#include <new>
#include <string_view>
#include <utility>

namespace XOS::UI::Detail {
namespace {
#if defined(_WIN32)
constexpr std::array kExtensions{VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME};
constexpr auto       kHandle     = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
constexpr auto       kOwner      = VK_QUEUE_FAMILY_EXTERNAL;
constexpr auto       kProperties = "vkGetMemoryWin32HandlePropertiesKHR";
#else
constexpr std::array kExtensions{
    VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
    VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
    VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME,
    VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME,
    VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME};
constexpr auto kHandle     = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
constexpr auto kOwner      = VK_QUEUE_FAMILY_FOREIGN_EXT;
constexpr auto kProperties = "vkGetMemoryFdPropertiesKHR";
#endif
constexpr VkImageUsageFlags kUsage =
    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
}  // namespace

/**
 * @brief Own each import until Ganesh has released its reference and the queue returns ownership.
 */
struct VulkanVideoImporter::Picture {
    /**
     * @brief Origin of the data retained for the current operation.
     */
    std::shared_ptr<const AV::VideoSurface> source_;

    /**
     * @brief Textures used by the vulkan video importer.
     */
    GrBackendTexture textures_[SkYUVAInfo::kMaxPlanes];

    /**
     * @brief Images used by the vulkan video importer.
     */
    VkImage images_[2]{};

    /**
     * @brief Memory used by the vulkan video importer.
     */
    VkDeviceMemory memory_[2]{};

    /**
     * @brief Whether the imported frame is waiting for its last GPU use.
     */
    bool retiring_{};

    /**
     * @brief Needs device teardown to retire safely.
     */
    bool quarantined_{};
};

/**
 * @brief Never make video interop a prerequisite for a Vulkan window.
 * @param instance Native instance handle.
 * @param get Get.
 * @param physical Physical device selected for rendering.
 * @param names Registered names in display order.
 * @return True if the operation succeeds.
 */
bool VulkanVideoImporter::Enable(
    VkInstance                instance,
    PFN_vkGetInstanceProcAddr get,
    VkPhysicalDevice          physical,
    std::vector<const char*>& names) {
    const auto enumerate = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
        get(instance, "vkEnumerateDeviceExtensionProperties"));
    std::uint32_t count{};
    if (!enumerate || enumerate(physical, nullptr, &count, nullptr) != VK_SUCCESS || !count) {
        return false;
    }
    std::vector<VkExtensionProperties> extensions(count);
    if (enumerate(physical, nullptr, &count, extensions.data()) != VK_SUCCESS) {
        return false;
    }
    for (std::string_view name : kExtensions) {
        if (!std::any_of(extensions.begin(), extensions.end(), [name](const auto& item) {
                return name == item.extensionName;
            })) {
            return false;
        }
    }
    names.insert(names.end(), kExtensions.begin(), kExtensions.end());
    return true;
}

/**
 * @brief Dispatch stays tied to the loader and logical device owning this window.
 * @param context Context for the current operation.
 * @param instance Native instance handle.
 * @param physical Physical device selected for rendering.
 * @param device Native device for this operation.
 * @param get Get.
 * @param load Load.
 */
VulkanVideoImporter::VulkanVideoImporter(
    GrDirectContext&          context,
    VkInstance                instance,
    VkPhysicalDevice          physical,
    VkDevice                  device,
    PFN_vkGetInstanceProcAddr get,
    PFN_vkGetDeviceProcAddr   load)
    : VideoImporter(context), physical_(physical), device_(device) {
    formats_ = reinterpret_cast<decltype(formats_)>(
        get(instance, "vkGetPhysicalDeviceImageFormatProperties2"));
    create_  = reinterpret_cast<decltype(create_)>(load(device, "vkCreateImage"));
    destroy_ = reinterpret_cast<decltype(destroy_)>(load(device, "vkDestroyImage"));
    requirements_ =
        reinterpret_cast<decltype(requirements_)>(load(device, "vkGetImageMemoryRequirements"));
    allocate_   = reinterpret_cast<decltype(allocate_)>(load(device, "vkAllocateMemory"));
    free_       = reinterpret_cast<decltype(free_)>(load(device, "vkFreeMemory"));
    bind_       = reinterpret_cast<decltype(bind_)>(load(device, "vkBindImageMemory"));
    properties_ = load(device, kProperties);
#if !defined(_WIN32)
    modifiers_ = reinterpret_cast<decltype(modifiers_)>(
        get(instance, "vkGetPhysicalDeviceFormatProperties2"));
#endif
}

/**
 * @brief Only called after the swap chain has drained and abandoned its Ganesh context.
 */
VulkanVideoImporter::~VulkanVideoImporter() {
    for (auto& picture : pictures_) {
        if (picture) {
            Destroy(*picture);
        }
    }
}

/**
 * @brief Return false for incomplete driver dispatch even when extensions were advertised.
 * @return True if the operation succeeds.
 */
bool VulkanVideoImporter::Available() const noexcept {
    return formats_ && create_ && destroy_ && requirements_ && allocate_ && free_ && bind_ &&
           properties_;
}

/**
 * @brief Match the actual platform interop protocol.
 * @return Frame format negotiated with the video decoder.
 */
AV::FrameOutput VulkanVideoImporter::Output() const noexcept {
#if defined(_WIN32)
    return AV::FrameOutput::SHARED_RGBA;
#else
    return AV::FrameOutput::PRESENTATION;
#endif
}

/**
 * @brief The decoder retains its handles. Vulkan takes ownership of a duplicate fd only.
 * @param picture Recorded drawing commands.
 * @param index Zero-based position in the collection.
 * @param size Requested dimensions.
 * @return True if the operation succeeds.
 */
bool VulkanVideoImporter::ImportPlane(Picture& picture, int index, SkISize size) {
    VkPhysicalDeviceExternalImageFormatInfo external{};
    external.sType      = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO;
    external.handleType = kHandle;
    VkExternalMemoryImageCreateInfo shared{};
    shared.sType       = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
    shared.handleTypes = kHandle;
#if defined(_WIN32)
    const auto                       format = VK_FORMAT_R8G8B8A8_UNORM;
    const auto                       tiling = VK_IMAGE_TILING_OPTIMAL;
    VkImportMemoryWin32HandleInfoKHR imported{};
    imported.sType      = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR;
    imported.handleType = kHandle;
    imported.handle     = picture.source_->native_handle_;
    VkMemoryWin32HandlePropertiesKHR properties{};
    properties.sType = VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR;
    if (reinterpret_cast<PFN_vkGetMemoryWin32HandlePropertiesKHR>(properties_)(
            device_, kHandle, imported.handle, &properties) != VK_SUCCESS) {
        return false;
    }
#else
    AV::Detail::DmaBufPlane plane;
    const bool              wide = picture.source_->format_ == AV::VideoSurface::Format::P010;
    if (!modifiers_ ||
        !plane.Read(picture.source_->native_handle_, index, size.width(), size.height(), wide) ||
        plane.modifier_ == AV::Detail::DmaBufPlane::kInvalidModifier) {
        return false;
    }
    const auto format = wide ? (index ? VK_FORMAT_R16G16_UNORM : VK_FORMAT_R16_UNORM)
                             : (index ? VK_FORMAT_R8G8_UNORM : VK_FORMAT_R8_UNORM);
    const auto tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;

    /*
     * Auxiliary compression planes require additional layout descriptors. Reject them before
     * creating an image, even when the modifier itself is supported by the driver.
     */
    auto& verified = verified_[index + (wide ? 2 : 0)];
    if (verified != plane.modifier_) {
        VkDrmFormatModifierPropertiesListEXT list{};
        list.sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT;
        VkFormatProperties2 properties{};
        properties.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2;
        properties.pNext = &list;
        modifiers_(physical_, format, &properties);
        std::vector<VkDrmFormatModifierPropertiesEXT> entries(list.drmFormatModifierCount);
        list.pDrmFormatModifierProperties = entries.data();
        modifiers_(physical_, format, &properties);
        if (!std::any_of(entries.begin(), entries.end(), [&](const auto& item) {
                constexpr auto needed = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                        VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
                return item.drmFormatModifier == plane.modifier_ &&
                       item.drmFormatModifierPlaneCount == 1 &&
                       (item.drmFormatModifierTilingFeatures & needed) == needed;
            })) {
            return false;
        }
        verified = plane.modifier_;
    }
    VkPhysicalDeviceImageDrmFormatModifierInfoEXT modifier{};
    modifier.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT;
    modifier.drmFormatModifier = plane.modifier_;
    modifier.sharingMode       = VK_SHARING_MODE_EXCLUSIVE;
    external.pNext             = &modifier;
    VkSubresourceLayout layout{};
    layout.offset   = plane.offset_;
    layout.rowPitch = plane.pitch_;
    VkImageDrmFormatModifierExplicitCreateInfoEXT explicitLayout{};
    explicitLayout.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT;
    explicitLayout.drmFormatModifier           = plane.modifier_;
    explicitLayout.drmFormatModifierPlaneCount = 1;
    explicitLayout.pPlaneLayouts               = &layout;
    shared.pNext                               = &explicitLayout;
    VkImportMemoryFdInfoKHR imported{};
    imported.sType      = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR;
    imported.handleType = kHandle;
    VkMemoryFdPropertiesKHR properties{};
    properties.sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR;
    if (reinterpret_cast<PFN_vkGetMemoryFdPropertiesKHR>(properties_)(
            device_, kHandle, plane.fd_, &properties) != VK_SUCCESS) {
        return false;
    }
#endif
    VkPhysicalDeviceImageFormatInfo2 query{};
    query.sType  = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2;
    query.pNext  = &external;
    query.format = format;
    query.type   = VK_IMAGE_TYPE_2D;
    query.tiling = tiling;
    query.usage  = kUsage;
    VkExternalImageFormatProperties support{};
    support.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES;
    VkImageFormatProperties2 limits{};
    limits.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2;
    limits.pNext = &support;
    const VkExtent3D extent{
        static_cast<std::uint32_t>(size.width()), static_cast<std::uint32_t>(size.height()), 1};
    if (formats_(physical_, &query, &limits) != VK_SUCCESS ||
        !(support.externalMemoryProperties.externalMemoryFeatures &
          VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) ||
        extent.width > limits.imageFormatProperties.maxExtent.width ||
        extent.height > limits.imageFormatProperties.maxExtent.height) {
        return false;
    }
    VkImageCreateInfo create{};
    create.sType     = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    create.pNext     = &shared;
    create.imageType = query.type;
    create.format    = format;
    create.extent    = extent;
    create.mipLevels = create.arrayLayers = 1;
    create.samples                        = VK_SAMPLE_COUNT_1_BIT;
    create.tiling                         = tiling;
    create.usage                          = kUsage;
    create.sharingMode                    = VK_SHARING_MODE_EXCLUSIVE;

    /*
     * Driver output parameters on a failed create must never reach the destroy path.
     */
    VkImage        image{};
    VkDeviceMemory memory{};
    if (create_(device_, &create, nullptr, &image) != VK_SUCCESS) {
        return false;
    }
    picture.images_[index] = image;
    VkMemoryRequirements requirements{};
    requirements_(device_, image, &requirements);
    const auto mask = requirements.memoryTypeBits & properties.memoryTypeBits;
    if (!mask) {
        return false;
    }
    VkMemoryDedicatedAllocateInfo dedicated{};
    dedicated.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
    dedicated.image = image;
    imported.pNext  = &dedicated;
    VkMemoryAllocateInfo allocation{};
    allocation.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.pNext           = &imported;
    allocation.allocationSize  = requirements.size;
    allocation.memoryTypeIndex = std::countr_zero(mask);
#if !defined(_WIN32)
    if (plane.size_ && plane.size_ < requirements.size) {
        return false;
    }
    imported.fd = fcntl(plane.fd_, F_DUPFD_CLOEXEC, 0);
    if (imported.fd < 0) {
        return false;
    }
#endif
    if (allocate_(device_, &allocation, nullptr, &memory) != VK_SUCCESS) {
#if !defined(_WIN32)
        close(imported.fd);
#endif
        return false;
    }
    picture.memory_[index] = memory;
    if (bind_(device_, image, memory, 0) != VK_SUCCESS) {
        return false;
    }
    GrVkImageInfo view;
    view.fImage              = image;
    view.fImageTiling        = tiling;
    view.fImageLayout        = VK_IMAGE_LAYOUT_GENERAL;
    view.fFormat             = format;
    view.fImageUsageFlags    = kUsage;
    view.fLevelCount         = 1;
    view.fCurrentQueueFamily = kOwner;
    auto& texture            = picture.textures_[index];
    texture                  = GrBackendTextures::MakeVk(size.width(), size.height(), view);
    return texture.isValid();
}

/**
 * @brief Unwind partial imports in the same order as completed ones.
 * @param picture Recorded drawing commands.
 */
void VulkanVideoImporter::Destroy(Picture& picture) noexcept {
    for (int i = 0; i < 2; ++i) {
        if (picture.images_[i]) {
            destroy_(device_, std::exchange(picture.images_[i], VK_NULL_HANDLE), nullptr);
        }
        if (picture.memory_[i]) {
            free_(device_, std::exchange(picture.memory_[i], VK_NULL_HANDLE), nullptr);
        }
    }
    picture.source_.reset();
}

/**
 * @brief Finish the queue-family transfer before allowing the decoder to recycle a surface.
 * @param shutdown Shutdown.
 */
void VulkanVideoImporter::Collect(bool shutdown) {
    if (context_.abandoned()) {
        return;
    }
    for (auto& picture : pictures_) {
        if (!picture || picture->quarantined_ || (!shutdown && picture.use_count() > 1)) {
            continue;
        }
        if (!picture->retiring_) {
            picture->retiring_ = true;
            const auto state =
                skgpu::MutableTextureStates::MakeVulkan(VK_IMAGE_LAYOUT_GENERAL, kOwner);
            for (const auto& texture : picture->textures_) {
                if (texture.isValid()) {
                    /*
                     * Shutdown drains the whole queue. Normal collection instead pins each
                     * allocation through its final queue-family transfer. A failed handoff
                     * cannot authorize the decoder to overwrite that allocation.
                     */
                    if (shutdown) {
                        context_.setBackendTextureState(texture, state);
                        continue;
                    }
                    auto* token = new (std::nothrow) std::shared_ptr<Picture>(picture);
                    if (!token ||
                        !context_.setBackendTextureState(
                            texture,
                            state,
                            nullptr,
                            [](void* ref) { delete static_cast<std::shared_ptr<Picture>*>(ref); },
                            token)) {
                        picture->quarantined_ = true;
                        break;
                    }
                }
            }
        } else if (picture.use_count() == 1) {
            Destroy(*picture);
            picture.reset();
        }
    }
}

/**
 * @brief Publish the whole picture or none of it. A partial plane import cannot be sampled.
 * @param source Source of the operation.
 * @param info Metadata for the current operation.
 * @return Imported image, or null when this path cannot handle the frame.
 */
sk_sp<SkImage> VulkanVideoImporter::Import(
    const std::shared_ptr<const AV::VideoSurface>& source,
    const SkYUVAInfo&                              info) {
    if (!Available() || context_.abandoned() || !source->native_handle_) {
        return {};
    }
#if defined(_WIN32)
    if (source->storage_ != AV::VideoSurface::Storage::DXGI_RGBA) {
        return {};
    }
#else
    if (source->storage_ != AV::VideoSurface::Storage::DRM_PRIME ||
        (source->format_ != AV::VideoSurface::Format::NV12 &&
         source->format_ != AV::VideoSurface::Format::P010) ||
        info.numPlanes() != 2) {
        return {};
    }
#endif
    Collect();
    auto slot = std::find(pictures_.begin(), pictures_.end(), nullptr);
    if (slot == pictures_.end()) {
        busy_ = true;
        return {};
    }
    auto picture     = std::make_shared<Picture>();
    picture->source_ = source;
    Common::ScopeExit rollback([&]() noexcept { Destroy(*picture); });
    const auto release = [](void* ref) { delete static_cast<std::shared_ptr<Picture>*>(ref); };
#if defined(_WIN32)
    if (!ImportPlane(*picture, 0, info.dimensions())) {
        return {};
    }
    *slot = picture;
    rollback.Release();
    return SkImages::BorrowTextureFrom(
        &context_,
        picture->textures_[0],
        kTopLeft_GrSurfaceOrigin,
        kRGBA_8888_SkColorType,
        kOpaque_SkAlphaType,
        nullptr,
        release,
        new std::shared_ptr<Picture>(picture));
#else
    SkISize sizes[SkYUVAInfo::kMaxPlanes];
    info.planeDimensions(sizes);
    if (!ImportPlane(*picture, 0, sizes[0]) || !ImportPlane(*picture, 1, sizes[1])) {
        return {};
    }
    GrYUVABackendTextures textures(info, picture->textures_, kTopLeft_GrSurfaceOrigin);
    if (!textures.isValid()) {
        return {};
    }
    *slot = picture;
    rollback.Release();
    return SkImages::TextureFromYUVATextures(
        &context_, textures, nullptr, release, new std::shared_ptr<Picture>(picture));
#endif
}
}  // namespace XOS::UI::Detail
