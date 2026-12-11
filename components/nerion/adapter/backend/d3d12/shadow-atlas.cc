/**
 * @file shadow-atlas.cc
 * @brief Allocate depth images that can be sampled with hardware PCF.
 */

#include "shadow-atlas.h"
#include "target.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Preserve compatible GPU storage and retire replacement resources by frame fence.
 * @param device Native graphics device.
 * @param slot Submission retaining the depth attachment and its descriptor.
 * @param size Physical atlas extent.
 */
void ShadowAtlas::Prepare(ID3D12Device* device, FrameSlot& slot, PixelSize size) {
    if (!image_ || size_ != size) {
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width            = size.width_;
        desc.Height           = size.height_;
        desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.Format                                                    = DXGI_FORMAT_R32_TYPELESS;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        auto image = Allocate(
            device, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        auto view = DescriptorHeap(device, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1);
        D3D12_DEPTH_STENCIL_VIEW_DESC depth{};
        depth.Format        = DXGI_FORMAT_D32_FLOAT;
        depth.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(
            image.Get(), &depth, view->GetCPUDescriptorHandleForHeapStart());
        size_  = size;
        image_ = std::move(image);
        view_  = std::move(view);
        cache_.Invalidate();
    }
    slot.references_.emplace_back(image_);
    slot.references_.emplace_back(view_);
}

}  // namespace XOS::Nerion::Detail::D3D
