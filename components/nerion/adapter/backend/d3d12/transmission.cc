/**
 * @file transmission.cc
 * @brief Capture and filter the scene color sampled by transmissive D3D12 materials.
 */

#include "encoder.h"

#include <algorithm>

namespace XOS::Nerion::Detail::D3D {
namespace {

/**
 * @brief Keep main and inset optical captures resident while bounding unused GPU scratch.
 */
constexpr std::size_t kRecentBackdropExtents = 2;
static_assert(maxFramebufferExtent <= 0xffff);

}  // namespace

/**
 * @brief Allocate the bounded backdrop lazily and retire replacements with the consuming frame.
 * @param cached Bounded image owned by this encoder.
 * @param size Requested base extent.
 * @param format Resolved straight-linear attachment format with premultiplied pixels.
 * @return Scratch image, shared sequentially by views on the same direct queue.
 */
Target&
Encoder::PrepareBackdrop(std::unique_ptr<Target>& cached, PixelSize size, DXGI_FORMAT format) {
    if (!cached || cached->size_ != size || cached->format_ != format) {
        cached = std::make_unique<Target>(device_, size, format, 1, Target::MipCount(size));
    }
    slot_->references_.emplace_back(cached->color_);
    slot_->references_.emplace_back(cached->colors_);
    return *cached;
}

/**
 * @brief Preserve the format's native clear conversion without capturing a full-sized image.
 * @param format Native scene color format.
 * @param color Straight clear color.
 * @return One-texel target ready for any optical sample.
 */
Target& Encoder::UniformBackdrop(DXGI_FORMAT format, const Color& color) {
    auto&       target = PrepareBackdrop(uniform_backdrop_, {1, 1}, format);
    auto*       list   = slot_->list_.Get();
    auto*       image  = target.color_.Get();
    const float premultiplied[]{
        color.r_ * color.a_, color.g_ * color.a_, color.b_ * color.a_, color.a_};
    Transition(list, image, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
    list->ClearRenderTargetView(target.ColorView(device_, 0), premultiplied, 0, nullptr);
    Transition(list, image, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COMMON);
    return target;
}

/**
 * @brief Resolve mirrored coverage to the regular color surface or the glass pyramid base.
 * @param source Target with four active samples per pixel.
 * @param destination Matching target with an independent single-sample color image.
 */
void Encoder::ResolveMirroredMsaa(Target& source, Target& destination) {
    const PixelRect  extent{0, 0, source.size_.width_, source.size_.height_};
    const std::array inputs{
        ImageInput{source.msaa_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET}
    };
    DrawFullscreen(destination, extent, extent, Program::MIRRORED_RESOLVE, 0, {}, inputs);
}

/**
 * @brief Consume the opaque resolve and build a premultiplied color pyramid on the GPU.
 * @param source Resolved color produced by the opaque range or the rear-layer capture.
 * @param clip Source-local rectangle sampled by the forward pass.
 * @param reuseSource True when only this draw samples the existing full-view auxiliary image.
 * @param resolveMsaa True when the active source can resolve straight into the full-view pyramid.
 * @param reflectRaster True if the active samples were rendered bottom-up.
 * @param scratch Cache for independent snapshots such as SSR. Null uses the glass cache.
 * @return Image containing the requested crop with all mips ready for sampling.
 */
Target& Encoder::CaptureBackdrop(
    Target&          source,
    const PixelRect& clip,
    bool             reuseSource,
    bool             resolveMsaa,
    bool             reflectRaster,
    BackdropCache*   scratch) {
    auto* list    = slot_->list_.Get();
    auto* capture = &source;

    /*
     * The planner can donate an auxiliary pyramid. Otherwise key private scratch
     * by the physical crop and typed color format, keeping SSR independent of glass.
     */
    if (!reuseSource) {
        auto&      cache  = scratch ? *scratch : transmission_backdrops_;
        const auto extent = clip.Size();
        const auto key    = (std::uint64_t(source.format_) << 32) |
                         (std::uint64_t(extent.width_) << 16) | std::uint64_t(extent.height_);
        auto& entry = cache.Use(key);

        /*
         * Earlier commands retain both resources through their fence. Evict idle
         * entries before allocating so a resize does not keep old pyramids resident.
         */
        cache.Trim(kRecentBackdropExtents, [](std::unique_ptr<Target>&) noexcept {});
        capture = &PrepareBackdrop(entry, extent, source.format_);
    }
    auto& target = *capture;
    auto* image  = target.color_.Get();
    if (resolveMsaa && reflectRaster) {
        /*
         * Refraction uses top-down projected UVs even when the beauty pass
         * uses the reflected grid. Preserve the MSAA samples for later glass.
         */
        ResolveMirroredMsaa(source, target);
    } else if (resolveMsaa) {
        /*
         * A full-view resolve writes the pyramid base directly. Retain per-sample color
         * and depth so its beauty pass can resume without any extra linear color copy.
         */
        auto* samples = source.msaa_.Get();
        Transition(
            list, samples, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
        Transition(list, image, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST, 0);
        list->ResolveSubresource(image, 0, samples, 0, source.format_);
        Transition(list, image, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COMMON, 0);
        Transition(
            list, samples, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    } else if (!reuseSource) {
        /*
         * A clipped View owns a smaller pyramid so filtering cannot bleed in nearby content.
         * Copy only the opaque resolve from mip zero, leaving camera depth untouched.
         */
        auto*                             opaque = source.color_.Get();
        const D3D12_TEXTURE_COPY_LOCATION from   = TextureMip(opaque, 0);
        const D3D12_TEXTURE_COPY_LOCATION to     = TextureMip(image, 0);
        const D3D12_BOX                   box{
            UINT(clip.x_),
            UINT(clip.y_),
            0,
            UINT(clip.x_ + clip.width_),
            UINT(clip.y_ + clip.height_),
            1};
        Transition(list, opaque, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE, 0);
        Transition(list, image, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST, 0);
        list->CopyTextureRegion(&to, 0, 0, 0, &from, &box);
        Transition(list, opaque, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON, 0);
        Transition(list, image, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON, 0);
    }
    if (target.levels_ <= 1) {
        return target;
    }

    /*
     * Each draw samples a one-mip descriptor and writes a disjoint mip of the same image.
     * Restore each mip to COMMON before the whole image is transitioned for glass draws.
     */
    BindPipeline({.program_ = Program::DOWNSAMPLE, .format_ = target.format_});
    BindTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    auto extent = target.size_;
    for (UINT mip = 1; mip < target.levels_; ++mip) {
        extent = {std::max(1, extent.width_ / 2), std::max(1, extent.height_ / 2)};
        const auto           rtv = target.ColorView(device_, mip);
        const D3D12_VIEWPORT viewport{0, 0, float(extent.width_), float(extent.height_), 0, 1};
        const D3D12_RECT     scissor{0, 0, extent.width_, extent.height_};
        Transition(
            list,
            image,
            D3D12_RESOURCE_STATE_COMMON,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            mip - 1);
        Transition(
            list, image, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET, mip);
        BindImage(image, 1, target.format_, mip - 1);
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->DrawInstanced(3, 1, 0, 0);
        Transition(
            list,
            image,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COMMON,
            mip - 1);
        Transition(
            list, image, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COMMON, mip);
    }
    return target;
}

}  // namespace XOS::Nerion::Detail::D3D
