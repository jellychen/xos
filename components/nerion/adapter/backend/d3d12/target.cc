/**
 * @file target.cc
 * @brief Allocate reusable native render targets for the compositor's physical frame slots.
 */

#include "target.h"

#include <algorithm>
#include <bit>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Count each floor-halved level through a single texel.
 * @param size Positive texture extent.
 * @return Number of native mip subresources for color.
 */
UINT Target::MipCount(PixelSize size) noexcept {
    return std::bit_width(UINT(std::max(size.width_, size.height_)));
}

/**
 * @brief Create CPU-only attachment descriptors or a frame-local shader-visible table.
 * @param device Native graphics device.
 * @param type Descriptor class.
 * @param count Number of entries.
 * @param visible Whether the command list binds this heap as a shader table.
 * @return Owned descriptor heap.
 */
ComPtr<ID3D12DescriptorHeap>
DescriptorHeap(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count, bool visible) {
    D3D12_DESCRIPTOR_HEAP_DESC desc{
        type,
        count,
        visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
        0};
    ComPtr<ID3D12DescriptorHeap> result;
    Check(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&result)), "allocate descriptors");
    return result;
}

/**
 * @brief Allocate a shader-readable color image. Match MSAA support on both color and depth.
 * @param device Native device.
 * @param size Target extent.
 * @param format RGBA8 or RGBA16F.
 * @param samples Desired coverage count.
 * @param levels Native mip count, including the scene raster's base level.
 * @param sampleDepth Allocate a typeless depth surface that can be sampled after drawing.
 */
Target::Target(
    ID3D12Device* device,
    PixelSize     size,
    DXGI_FORMAT   format,
    UINT          samples,
    UINT          levels,
    bool          sampleDepth)
    : size_(size),
      format_(format),
      samples_(samples),
      requested_samples_(samples),
      levels_(levels),
      sample_depth_(sampleDepth) {
    const auto supports = [&](DXGI_FORMAT sampleFormat) {
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS query{
            sampleFormat, samples_, D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE, 0};
        return SUCCEEDED(device->CheckFeatureSupport(
                   D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &query, sizeof(query))) &&
               query.NumQualityLevels;
    };
    while (samples_ > 1 && (!supports(format_) || !supports(DXGI_FORMAT_D32_FLOAT))) {
        samples_ >>= 1;
    }
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width            = size.width_;
    desc.Height           = size.height_;
    desc.DepthOrArraySize = desc.SampleDesc.Count = 1;
    desc.MipLevels                                = UINT16(levels_);
    desc.Format                                   = format_;
    desc.Flags                                    = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    color_ = Allocate(device, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
    colors_ =
        DescriptorHeap(device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, levels_ + unsigned(samples_ > 1));

    /*
     * Place the optional MSAA descriptor directly after the base mip, so existing scene
     * raster binding can reach it without disturbing the smaller resolve-level views.
     */
    for (UINT mip = 0; mip < levels_; ++mip) {
        D3D12_RENDER_TARGET_VIEW_DESC view{};
        view.Format             = format_;
        view.ViewDimension      = D3D12_RTV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipSlice = mip;
        device->CreateRenderTargetView(color_.Get(), &view, ColorView(device, mip));
    }
}

/**
 * @brief Fetch a single resolved-mip descriptor without keeping a separate handle array.
 * @param device Native graphics device.
 * @param level Resolved mip zero or one of its optically filtered reductions.
 * @return CPU descriptor for exactly this mip.
 */
D3D12_CPU_DESCRIPTOR_HANDLE Target::ColorView(ID3D12Device* device, UINT level) const {
    auto result = colors_->GetCPUDescriptorHandleForHeapStart();
    result.ptr += (level + unsigned(level > 0 && samples_ > 1)) *
                  device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    return result;
}

/**
 * @brief Publish depth and MSAA attachments together so allocation failures remain retryable.
 * @param device Native device owning the resolved color image.
 */
void Target::PrepareScene(ID3D12Device* device) {
    if (depth_) {
        return;
    }
    auto desc             = color_->GetDesc();
    desc.SampleDesc.Count = samples_;
    desc.MipLevels        = 1;
    if (samples_ > 1 && !msaa_) {
        msaa_ = Allocate(device, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        auto handle = colors_->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        device->CreateRenderTargetView(msaa_.Get(), nullptr, handle);
    }
    /*
     * A sampled surface uses the same D32 precision, with an R32 shader view. Ordinary
     * and multisample depth keep the render-only allocation and native sample count.
     */
    desc.Format = sample_depth_ ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_D32_FLOAT;
    desc.Flags  = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    if (!sample_depth_) {
        desc.Flags |= D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
    }
    auto descriptors = DescriptorHeap(device, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1);
    auto depth = Allocate(device, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    D3D12_DEPTH_STENCIL_VIEW_DESC view{};
    view.Format = DXGI_FORMAT_D32_FLOAT;
    view.ViewDimension =
        samples_ > 1 ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
    device->CreateDepthStencilView(
        depth.Get(), &view, descriptors->GetCPUDescriptorHandleForHeapStart());
    depths_ = std::move(descriptors);
    depth_  = std::move(depth);
}

}  // namespace XOS::Nerion::Detail::D3D
