/**
 * @file target.cc
 * @brief Allocate reusable native render targets for the compositor's physical frame slots.
 */

#include "target.h"

#include <algorithm>
#include <bit>

namespace XOS::Nerion::Detail::D3D {
namespace {

/**
 * @brief Select a coverage count supported by both the color and depth formats.
 * @param device Device that will allocate the raster attachments.
 * @param format Typed raster color format, independent of the host image's storage type.
 * @param requested Desired number of samples per pixel.
 * @return Highest usable power of two at or below the requested sample count.
 */
UINT SupportedSamples(ID3D12Device* device, DXGI_FORMAT format, UINT requested) {
    const auto supports = [&](DXGI_FORMAT sampleFormat) {
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS query{
            sampleFormat, requested, D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE, 0};
        return SUCCEEDED(device->CheckFeatureSupport(
                   D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &query, sizeof(query))) &&
               query.NumQualityLevels;
    };

    /*
     * D3D12 requires matching counts for every attachment bound to the raster pass.
     */
    while (requested > 1 && (!supports(format) || !supports(DXGI_FORMAT_D32_FLOAT))) {
        requested >>= 1;
    }
    return requested;
}

/**
 * @brief Describe an internal color attachment independently of the imported image.
 * @param size Physical extent in pixels.
 * @param format Typed format used by the color pipeline.
 * @param samples Coverage samples used by the raster attachment.
 * @param levels Number of mip levels in the color resource.
 * @return Default-heap texture layout usable as a render target.
 */
D3D12_RESOURCE_DESC
ColorDescription(PixelSize size, DXGI_FORMAT format, UINT samples, UINT levels) {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width            = size.width_;
    desc.Height           = size.height_;
    desc.DepthOrArraySize = 1;
    desc.MipLevels        = UINT16(levels);
    desc.Format           = format;
    desc.SampleDesc.Count = samples;
    desc.Flags            = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    return desc;
}

}  // namespace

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
      samples_(SupportedSamples(device, format, samples)),
      requested_samples_(samples),
      levels_(levels),
      sample_depth_(sampleDepth) {
    const auto desc = ColorDescription(size, format, 1, levels);
    color_          = Allocate(device, desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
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
 * @brief Cache descriptors and raster layout for a terminal host or swap-chain target.
 * @param device Graphics device that owns the descriptors.
 * @param size Physical extent selected by the compositor.
 * @param samples Requested raster samples prior to the native resolve.
 * @param sampleDepth Whether the pass plan samples depth after rasterizing.
 * @param format Linear render-target view of the imported color layout.
 */
Target::Target(
    ID3D12Device* device,
    PixelSize     size,
    UINT          samples,
    bool          sampleDepth,
    DXGI_FORMAT   format)
    : size_(size),
      format_(format),
      samples_(SupportedSamples(device, format_, samples)),
      requested_samples_(samples),
      sample_depth_(sampleDepth),
      colors_(DescriptorHeap(device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1 + unsigned(samples_ > 1))) {
}

/**
 * @brief Install the external texture in descriptor zero for the current recording.
 * @param device Graphics device that writes the render-target view.
 * @param color Native renderable RGBA8 resource.
 */
void Target::BindOutputColor(ID3D12Device* device, ID3D12Resource* color) {
    /*
     * The compositor has already applied its output transfer. Use a linear RTV even
     * when the allocation is typeless so the write does not apply a second conversion.
     */
    D3D12_RENDER_TARGET_VIEW_DESC view{};
    view.Format        = format_;
    view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    device->CreateRenderTargetView(color, &view, colors_->GetCPUDescriptorHandleForHeapStart());
    color_ = color;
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
    /*
     * A typeless external resolve target still needs a typed multisample source.
     * Create internal attachments from the raster layout, irrespective of host flags.
     */
    auto desc = ColorDescription(size_, format_, samples_, 1);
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
