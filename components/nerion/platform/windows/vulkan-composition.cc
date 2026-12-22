/**
 * @file vulkan-composition.cc
 * @brief GPU-only bridge from Vulkan to a premultiplied DirectComposition visual.
 */

#include "vulkan-composition.h"
#include "../../adapter/backend/vulkan/context.h"

#include <windows.h>
#include <vulkan/vulkan_win32.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <cstring>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Detail {
namespace {
using Microsoft::WRL::ComPtr;
constexpr auto handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
constexpr auto format = VK_FORMAT_R8G8B8A8_UNORM;
constexpr auto dxgiFormat = DXGI_FORMAT_R8G8B8A8_UNORM;

void CheckComposition(HRESULT result, const char* operation) {
    if (FAILED(result)) {
        throw std::runtime_error(std::string(operation) + " (HRESULT " + std::to_string(result) + ")");
    }
}

struct SharedImage {
    explicit SharedImage(VkDevice device) : device_(device) {}
    ~SharedImage() {
        vkDestroyImage(device_, image_, nullptr);
        vkFreeMemory(device_, memory_, nullptr);
    }
    SharedImage(const SharedImage&) = delete;
    SharedImage& operator=(const SharedImage&) = delete;

    VkDevice device_;
    VkImage image_{};
    VkDeviceMemory memory_{};
    ComPtr<ID3D11Texture2D> texture_;
    ComPtr<IDXGIKeyedMutex> mutex_;
};

struct SharedHandle {
    HANDLE handle_{};
    ~SharedHandle() {
        if (handle_) CloseHandle(handle_);
    }
};
}

struct VulkanComposition::State {
    const VulkanContext& context_;
    HWND window_;
    ComPtr<IDXGIFactory4> factory_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> immediate_;
    ComPtr<IDCompositionDevice> composition_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<IDXGISwapChain1> chain_;
    ComPtr<ID3D11Texture2D> output_;
    std::unique_ptr<SharedImage> shared_;
    const uint64_t write_ = 0, read_ = 1;
    const uint32_t timeout_ = 5000;
    VkWin32KeyedMutexAcquireReleaseInfoKHR submission_{};

    State(const VulkanContext& context, HWND window) : context_(context), window_(window) {
        // Match by adapter LUID. Importing on a different GPU is not valid on hybrid laptops.
        VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id};
        const auto query = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
            vkGetInstanceProcAddr(context.instance_, "vkGetPhysicalDeviceProperties2"));
        if (query) query(context.physical_, &properties);
        if (!id.deviceLUIDValid || !IsWindow(window)) {
            throw std::runtime_error("Vulkan composition needs a live HWND and adapter LUID");
        }
        // Let automatic backend selection reject unsupported external image
        // formats at attach time, before installing the composition visual.
        const auto formats = reinterpret_cast<PFN_vkGetPhysicalDeviceImageFormatProperties2>(
            vkGetInstanceProcAddr(context.instance_, "vkGetPhysicalDeviceImageFormatProperties2"));
        const VkPhysicalDeviceExternalImageFormatInfo external{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
            .handleType = handleType};
        const VkPhysicalDeviceImageFormatInfo2 info{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2, .pNext = &external,
            .format = format, .type = VK_IMAGE_TYPE_2D, .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT};
        VkExternalImageFormatProperties support{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
        VkImageFormatProperties2 limits{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, &support};
        if (!formats || formats(context.physical_, &info, &limits) != VK_SUCCESS ||
            !(support.externalMemoryProperties.externalMemoryFeatures &
              VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT)) {
            throw std::runtime_error("Vulkan cannot import a DirectComposition RGBA texture");
        }
        LUID luid{};
        static_assert(sizeof(luid) == VK_LUID_SIZE);
        std::memcpy(&luid, id.deviceLUID, sizeof(luid));
        CheckComposition(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory_)), "Create DXGI factory");
        ComPtr<IDXGIAdapter> adapter;
        CheckComposition(factory_->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter)), "Match Vulkan adapter");
        CheckComposition(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device_, nullptr,
            &immediate_), "Open composition device");
        CheckComposition(DCompositionCreateDevice2(nullptr, IID_PPV_ARGS(&composition_)),
                         "Create Vulkan composition visual device");
        CheckComposition(composition_->CreateTargetForHwnd(window, FALSE, &target_), "Attach visual");
        CheckComposition(composition_->CreateVisual(&visual_), "Create window visual");
        CheckComposition(target_->SetRoot(visual_.Get()), "Set composition root");
    }

    std::unique_ptr<SharedImage> CreateShared(PixelSize size) const {
        const auto device = context_.device_;
        auto shared = std::make_unique<SharedImage>(device);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = UINT(size.width_);
        desc.Height = UINT(size.height_);
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = dxgiFormat;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        CheckComposition(device_->CreateTexture2D(&desc, nullptr, &shared->texture_),
                         "Allocate shared composition texture");
        CheckComposition(shared->texture_.As(&shared->mutex_), "Acquire texture mutex");
        ComPtr<IDXGIResource1> resource;
        CheckComposition(shared->texture_.As(&resource), "Query shared texture");
        SharedHandle handle;
        CheckComposition(resource->CreateSharedHandle(nullptr,
            DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &handle.handle_),
            "Export composition texture");

        const VkExternalMemoryImageCreateInfo external{
            .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, .handleTypes = handleType};
        const VkImageCreateInfo image{
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = &external,
            .imageType = VK_IMAGE_TYPE_2D, .format = format, .extent = {desc.Width, desc.Height, 1},
            .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
        CheckVulkan(vkCreateImage(device, &image, nullptr, &shared->image_), "Create composition image");
        const auto query = reinterpret_cast<PFN_vkGetMemoryWin32HandlePropertiesKHR>(
            vkGetDeviceProcAddr(device, "vkGetMemoryWin32HandlePropertiesKHR"));
        if (!query) throw std::runtime_error("Missing Vulkan Win32 memory import");
        VkMemoryWin32HandlePropertiesKHR props{VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
        CheckVulkan(query(device, handleType, handle.handle_, &props), "Query composition memory");
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, shared->image_, &requirements);
        const VkMemoryDedicatedAllocateInfo dedicated{
            .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .image = shared->image_};
        const VkImportMemoryWin32HandleInfoKHR imported{
            .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR, .pNext = &dedicated,
            .handleType = handleType, .handle = handle.handle_};
        const VkMemoryAllocateInfo allocation{
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &imported,
            .allocationSize = requirements.size,
            .memoryTypeIndex = context_.MemoryType(requirements.memoryTypeBits & props.memoryTypeBits, 0)};
        CheckVulkan(vkAllocateMemory(device, &allocation, nullptr, &shared->memory_),
                    "Import composition texture");
        CheckVulkan(vkBindImageMemory(device, shared->image_, shared->memory_, 0),
                    "Bind composition texture");
        return shared;
    }
};

VulkanComposition::VulkanComposition(const VulkanContext& context, void* window)
    : state_(std::make_unique<State>(context, static_cast<HWND>(window))) {}

VulkanComposition::~VulkanComposition() = default;

bool VulkanComposition::Alive() const noexcept {
    return IsWindow(state_->window_) != FALSE;
}

void VulkanComposition::Resize(PixelSize size) {
    auto& s = *state_;
    auto next = s.CreateShared(size);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = UINT(size.width_);
    desc.Height = UINT(size.height_);
    desc.Format = dxgiFormat;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 3;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    if (!s.chain_) {
        ComPtr<IDXGISwapChain1> chain;
        CheckComposition(s.factory_->CreateSwapChainForComposition(
            s.device_.Get(), &desc, nullptr, &chain), "Create Vulkan composition chain");
        CheckComposition(s.visual_->SetContent(chain.Get()), "Set composition content");
        CheckComposition(s.composition_->Commit(), "Commit composition chain");
        s.chain_ = std::move(chain);
    } else {
        s.output_.Reset();
        s.immediate_->Flush();
        CheckComposition(s.chain_->ResizeBuffers(0, desc.Width, desc.Height, dxgiFormat, 0),
                         "Resize Vulkan composition chain");
    }
    // D3D11 keeps buffer zero as the logical backbuffer across flip presents.
    CheckComposition(s.chain_->GetBuffer(0, IID_PPV_ARGS(&s.output_)), "Acquire composition buffer");
    s.shared_ = std::move(next);
    s.submission_ = {
        .sType = VK_STRUCTURE_TYPE_WIN32_KEYED_MUTEX_ACQUIRE_RELEASE_INFO_KHR,
        .acquireCount = 1, .pAcquireSyncs = &s.shared_->memory_, .pAcquireKeys = &s.write_,
        .pAcquireTimeouts = &s.timeout_, .releaseCount = 1,
        .pReleaseSyncs = &s.shared_->memory_, .pReleaseKeys = &s.read_};
}

VkImage VulkanComposition::BeginCopy(VkCommandBuffer commands) const {
    const auto& s = *state_;
    // Each handoff replaces the entire image. No prior color contents are needed.
    const VkImageMemoryBarrier acquire{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL, .dstQueueFamilyIndex = s.context_.graphics_family_,
        .image = s.shared_->image_, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &acquire);
    return s.shared_->image_;
}

void VulkanComposition::EndCopy(VkCommandBuffer commands) const {
    const auto& s = *state_;
    const VkImageMemoryBarrier release{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
        .srcQueueFamilyIndex = s.context_.graphics_family_, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
        .image = s.shared_->image_, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &release);
}

const void* VulkanComposition::Submission() const noexcept {
    return &state_->submission_;
}

void VulkanComposition::Present() {
    auto& s = *state_;
    if (s.shared_->mutex_->AcquireSync(s.read_, s.timeout_) != S_OK) {
        throw std::runtime_error("Vulkan composition texture handoff failed");
    }
    s.immediate_->CopyResource(s.output_.Get(), s.shared_->texture_.Get());
    CheckComposition(s.shared_->mutex_->ReleaseSync(s.write_), "Return composition texture");
    CheckComposition(s.chain_->Present(0, 0), "Present Vulkan composition frame");
}

}  // namespace XOS::Nerion::Detail
