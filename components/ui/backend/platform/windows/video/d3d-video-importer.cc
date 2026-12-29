/**
 * @file d3d-video-importer.cc
 * @brief Sample the decoder's GPU-converted texture from Ganesh Direct3D.
 */

#include "d3d-video-importer.h"
#include "../../../../../nerion/adapter/backend/d3d12/skia-interop.h"

#include "include/gpu/ganesh/SkImageGanesh.h"

namespace XOS::UI::Detail {

/**
 * @brief The resource is immutable after publication, with no outstanding decoder writes.
 * @param source Source of the operation.
 * @param info Metadata for the current operation.
 * @return Imported image, or null when this path cannot handle the frame.
 */
sk_sp<SkImage> D3dVideoImporter::Import(
    const std::shared_ptr<const AV::VideoSurface>& source,
    const SkYUVAInfo&                              info) {
    if (source->storage_ != AV::VideoSurface::Storage::DXGI_RGBA || !source->native_handle_ ||
        context_.abandoned()) {
        return {};
    }
    GrD3DTextureResourceInfo resource;
    if (FAILED(device_.OpenSharedHandle(
            source->native_handle_,
            __uuidof(ID3D12Resource),
            reinterpret_cast<void**>(&resource.fResource)))) {
        return {};
    }
    const auto desc = resource.fResource->GetDesc();
    const auto size = info.dimensions();
    if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM || desc.Width != UINT(size.width()) ||
        desc.Height != UINT(size.height()) || desc.DepthOrArraySize != 1 || desc.MipLevels != 1 ||
        desc.SampleDesc.Count != 1 || (desc.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)) {
        return {};
    }
    resource.fFormat        = desc.Format;
    resource.fLevelCount    = 1;
    resource.fResourceState = D3D12_RESOURCE_STATE_COMMON;
#if __has_include("include/gpu/ganesh/d3d/GrD3DBackendSurface.h")
    const auto texture = GrBackendTextures::MakeD3D(size.width(), size.height(), resource);
#else
    const GrBackendTexture texture(size.width(), size.height(), resource);
#endif
    /*
     * The D3D12 resource owns a reference to the allocation after OpenSharedHandle.
     */
    return SkImages::BorrowTextureFrom(
        &context_,
        texture,
        kTopLeft_GrSurfaceOrigin,
        kRGBA_8888_SkColorType,
        kOpaque_SkAlphaType,
        nullptr);
}
}  // namespace XOS::UI::Detail
