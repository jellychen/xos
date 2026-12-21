/**
 * @file graphics.h
 * @brief Native allocation and error handling shared by the Windows raster backend.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_GRAPHICS_H
#define NXR_RENDER_ADAPTER_D3D12_GRAPHICS_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdio>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Retain native interfaces independently of the application's reference count.
 */
using Microsoft::WRL::ComPtr;

/**
 * @brief Number of typed color formats used by graphics pipeline caches.
 */
inline constexpr unsigned kColorFormatCount = 3;

/**
 * @brief Address the typed format variant without rebuilding the shader stages.
 * @param format RGBA8, RGBA16F or BGRA8 render-target format.
 * @return Slot shared by the built-in and authored pipeline caches.
 */
[[nodiscard]] constexpr unsigned ColorFormatIndex(DXGI_FORMAT format) noexcept {
    return format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 1u
           : format == DXGI_FORMAT_B8G8R8A8_UNORM   ? 2u
                                                    : 0u;
}

/**
 * @brief Attach the operation and HRESULT to a failed native call.
 * @param result Native return code.
 * @param operation Diagnostic identifying the failing operation.
 */
inline void Check(HRESULT result, const char* operation) {
    if (FAILED(result)) {
        char code[16]{};
        std::snprintf(code, sizeof(code), "0x%08lx", static_cast<unsigned long>(result));
        throw std::runtime_error(std::string{"D3D12 "} + operation + " failed (" + code + ")");
    }
}

/**
 * @brief Request a committed, single-node resource with the requested initial access.
 * @param device Owning GPU.
 * @param description Native buffer or texture layout.
 * @param heap Memory visibility.
 * @param state First access to the allocation.
 * @param resource Empty destination receiving a strong reference on success.
 * @return Native status for a caller that can recover from selected allocation failures.
 */
inline HRESULT TryAllocate(
    ID3D12Device*              device,
    const D3D12_RESOURCE_DESC& description,
    D3D12_HEAP_TYPE            heap,
    D3D12_RESOURCE_STATES      state,
    ComPtr<ID3D12Resource>&    resource) noexcept {
    D3D12_HEAP_PROPERTIES properties{};
    properties.Type             = heap;
    properties.CreationNodeMask = properties.VisibleNodeMask = 1;
    return device->CreateCommittedResource(
        &properties, D3D12_HEAP_FLAG_NONE, &description, state, nullptr, IID_PPV_ARGS(&resource));
}

/**
 * @brief Create a required committed resource with the requested initial access.
 * @param device Owning GPU.
 * @param description Native buffer or texture layout.
 * @param heap Memory visibility.
 * @param state First access to the allocation.
 * @return Strong reference to the allocated resource.
 * @throws std::runtime_error The device could not create the required allocation.
 */
inline ComPtr<ID3D12Resource> Allocate(
    ID3D12Device*              device,
    const D3D12_RESOURCE_DESC& description,
    D3D12_HEAP_TYPE            heap,
    D3D12_RESOURCE_STATES      state) {
    ComPtr<ID3D12Resource> resource;
    Check(TryAllocate(device, description, heap, state, resource), "allocate resource");
    return resource;
}

/**
 * @brief Describe a row-major linear buffer for copy, input assembly or readback.
 * @param bytes Required size in bytes.
 * @return Buffer description accepted by Allocate.
 */
inline D3D12_RESOURCE_DESC BufferDescription(UINT64 bytes) noexcept {
    D3D12_RESOURCE_DESC result{};
    result.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    result.Width     = bytes;
    result.Height = result.DepthOrArraySize = result.MipLevels = result.SampleDesc.Count = 1;
    result.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return result;
}

/**
 * @brief Address a color texture's mip for an explicit copy operation.
 * @param resource Native 2D color image with a single array slice.
 * @param mip Zero-based mip level in the texture.
 * @return Copy location borrowing the resource from its current owner.
 */
inline D3D12_TEXTURE_COPY_LOCATION TextureMip(ID3D12Resource* resource, UINT mip) noexcept {
    D3D12_TEXTURE_COPY_LOCATION location{};
    location.pResource        = resource;
    location.Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    location.SubresourceIndex = mip;
    return location;
}

/**
 * @brief Transition a resource or one of its subresources in submission order.
 * @param list Recording command list.
 * @param resource Texture or buffer whose access changes.
 * @param before Previous access.
 * @param after Access needed by the next command.
 * @param subresource Native mip and slice index, or every subresource by default.
 */
inline void Transition(
    ID3D12GraphicsCommandList* list,
    ID3D12Resource*            resource,
    D3D12_RESOURCE_STATES      before,
    D3D12_RESOURCE_STATES      after,
    UINT                       subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) noexcept {
    if (before != after) {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type       = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {resource, subresource, before, after};
        list->ResourceBarrier(1, &barrier);
    }
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
