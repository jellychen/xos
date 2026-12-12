/**
 * @file screen-lighting.cc
 * @brief Own shared opaque guides and order the D3D12 screen-lighting resolves.
 */

#include "encoder.h"

namespace XOS::Nerion::Detail::D3D {

namespace {

/**
 * @brief Bound scratch reuse while retaining common main and inset View extents.
 */
constexpr std::size_t kRecentExtents = 2;

/**
 * @brief Index scratch textures by their exact physical dimensions.
 * @param size Validated positive dimensions represented by signed integers.
 * @return Exact extent key for the screen-lighting scratch cache.
 */
std::uint64_t ExtentKey(PixelSize size) noexcept {
    return (std::uint64_t(size.width_) << 32) | std::uint32_t(size.height_);
}

}  // namespace

/**
 * @brief Resolve scratch attachments and retain active resources through GPU execution.
 * @param cache Most recently used guide or reduced-size targets.
 * @param size Physical extent shared by the entries.
 * @param formats Format of each used slot. UNKNOWN skips an inactive slot.
 * @return Targets starting in COMMON state and reusable in command-list order.
 */
Encoder::ScreenTargets& Encoder::PrepareScreenTargets(
    PipelineLru<std::uint64_t, ScreenTargets>& cache,
    PixelSize                                  size,
    std::span<const DXGI_FORMAT>               formats) {
    auto& targets = cache.Use(ExtentKey(size));
    for (std::size_t index = 0; index < formats.size(); ++index) {
        const auto format = formats[index];
        if (format == DXGI_FORMAT_UNKNOWN) {
            continue;
        }
        auto& target = targets[index];
        if (!target) {
            target = std::make_unique<Target>(device_, size, format, 1);
        }
        slot_->references_.emplace_back(target->color_);
        slot_->references_.emplace_back(target->colors_);
    }

    /*
     * Cached objects can retire immediately because each recording already
     * holds strong references to its native resources and descriptor heaps.
     */
    cache.Trim(kRecentExtents, [](ScreenTargets&) noexcept {});
    return targets;
}

/**
 * @brief Run configured opaque lighting while sharing one set of readable guide states.
 * @param frame Frame carrying retained history references.
 * @param pass Scene lighting and visible bounds.
 * @param lighting Projection and camera used by the fullscreen shaders.
 * @param target Opaque color in COMMON and depth in DEPTH_WRITE state.
 * @param guides Opaque MRT outputs in RENDER_TARGET state.
 * @param environment Readable environment atlas, or null when no atlas was configured.
 */
void Encoder::ResolveScreenLighting(
    const Frame&         frame,
    const DrawPass&      pass,
    const SceneLighting& lighting,
    Target&              target,
    const ScreenTargets& guides,
    ID3D12Resource*      environment) {
    const auto&                           screen      = *pass.screen_lighting_;
    auto* const                           list        = slot_->list_.Get();
    constexpr auto                        kShaderRead = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    std::array<D3D12_RESOURCE_BARRIER, 5> states{};
    UINT                                  count = 0;
    const auto addState = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES prior) {
        auto& barrier      = states[count++];
        barrier.Type       = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {
            resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, prior, kShaderRead};
    };
    addState(target.depth_.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE);
    addState(guides[0]->color_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET);
    if (screen.occlusion_) {
        addState(guides[1]->color_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    if (screen.indirect_) {
        addState(guides[2]->color_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    if (screen.reflections_) {
        addState(guides[3]->color_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    list->ResourceBarrier(count, states.data());

    auto* opaque = target.color_.Get();
    if (screen.reflections_) {
        /*
         * Keep the full-guide pixel coordinates when capturing the source mip chain.
         * Independent scratch preserves the rear layer already bound by transmission.
         */
        const PixelRect full{0, 0, target.size_.width_, target.size_.height_};
        auto& source = CaptureBackdrop(target, full, false, false, false, &reflection_backdrops_);
        ResolveReflections(frame, pass, lighting, target, source, guides, environment);
        opaque = source.color_.Get();
    }

    /*
     * Diffuse tracing samples the original opaque beauty. AO subsequently
     * subtracts only blocked ambient energy, leaving the new bounce intact.
     */
    if (screen.indirect_) {
        ResolveIndirectLight(frame, pass, lighting, target, opaque, guides);
    }
    if (screen.occlusion_) {
        ResolveAmbientOcclusion(pass, lighting, target, guides);
    }

    /*
     * Preserve opaque depth for transparent draws and return each scratch
     * resource to the common state expected by the next View.
     */
    for (UINT index = 0; index < count; ++index) {
        states[index].Transition.StateBefore = kShaderRead;
        states[index].Transition.StateAfter =
            index == 0 ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_COMMON;
    }
    list->ResourceBarrier(count, states.data());
}

}  // namespace XOS::Nerion::Detail::D3D
