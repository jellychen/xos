/**
 * @file nerion-host.cc
 * @brief Coordinates ordered GPU writes and direct texture sampling on the window device.
 */

#include "nerion-host.h"

#if defined(XOS_UI_HAS_NERION)
#include "../../nerion/isolated.h"
#include "../../../common/functional/scope-exit.h"

#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#if defined(NXR_HAS_D3D12) && defined(SK_DIRECT3D)
#include "../../nerion/adapter/backend/d3d12/skia-interop.h"
#endif
#if defined(SK_METAL)
#include "include/gpu/ganesh/mtl/GrMtlBackendSurface.h"
#endif
#if defined(NXR_HAS_GLES)
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#endif
#if defined(NXR_HAS_VULKAN)
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
#endif

#include <algorithm>
#include <stdexcept>
#include <vector>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Live windows on this UI thread. Registration never retains the native device.
 */
thread_local std::vector<NerionHost*> hosts;

}

/**
 * @brief Defer all producer allocations until an embedded element is actually painted.
 * @param context Context for the current operation.
 * @param options Configuration for this request.
 */
NerionHost::NerionHost(GrDirectContext& context, Nerion::IsolatedOptions options)
    : context_(context), options_(std::move(options)) {
    /*
     * MakeSurface tags the borrowed image as sRGB. Declare that consumer once so every
     * peer can restore the right transfer after a temporary application override.
     */
    options_.transparent_background_ = true;
    options_.host_.display_srgb_     = true;
    hosts.push_back(this);
}

/**
 * @brief Retire the producer while the native renderer can still service its commands.
 */
NerionHost::~NerionHost() {
    std::erase(hosts, this);
    if (renderer_ && options_.host_.backend_ == Nerion::Backend::GLES) {
        /*
         * The borrowed EGL context can outlive this host. Releasing the last producer
         * destroys its GL objects and can change bindings cached by the UI's Ganesh context.
         */
        views_.clear();
        renderer_.reset();
        context_.resetContext();
    }
}

/**
 * @brief Look up the actual tile replay device, even when several windows are painting.
 * @param device Native device for this operation.
 * @return Matching implementation, or null if unavailable.
 */
NerionHost* NerionHost::Find(GrDirectContext::DirectContextID device) noexcept {
    for (auto* host : hosts) {
        if (host->context_.directContextID() == device) {
            return host;
        }
    }
    return nullptr;
}

/**
 * @brief Resolve the widget only within this window's live registry.
 * @param view Widget requesting access on the submission thread.
 * @return Weak logical renderer handle, empty before successful setup.
 */
std::weak_ptr<Nerion::Isolated> NerionHost::GetRenderer(const NerionView& view) const noexcept {
    const auto entry = views_.find(&view);
    return entry == views_.end() ? std::weak_ptr<Nerion::Isolated>{} : entry->second;
}

/**
 * @brief Drop only the departing widget's renderer and compositor state.
 * @param view Widget previously painted on this device.
 */
void NerionHost::ReleaseRenderer(const NerionView& view) noexcept {
    views_.erase(&view);
}

/**
 * @brief Match the native producer's channel order and texture origin.
 * @param size Requested dimensions.
 * @return Shared render surface, or null on allocation failure.
 */
sk_sp<SkSurface> NerionHost::MakeSurface(SkISize size) const {
    const auto backend = options_.host_.backend_;
    const auto color =
        backend == Nerion::Backend::METAL ? kBGRA_8888_SkColorType : kRGBA_8888_SkColorType;
    const auto origin =
        backend == Nerion::Backend::GLES ? kBottomLeft_GrSurfaceOrigin : kTopLeft_GrSurfaceOrigin;
    const auto info = SkImageInfo::Make(size, color, kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
    return SkSurfaces::RenderTarget(&context_, skgpu::Budgeted::kNo, info, 1, origin, nullptr);
}

/**
 * @brief Flush prior consumers, render into a writable texture, and publish its final state.
 * @param view View involved in this operation.
 * @param root Root of the hierarchy.
 * @param surface Native or rendering surface.
 * @param ratio Ratio.
 * @param setup Setup.
 * @param replace Replace.
 * @return Rendered image, or null when rendering failed.
 */
sk_sp<SkImage> NerionHost::Draw(
    const NerionView&                             view,
    const Nerion::View*                           root,
    SkSurface&                                    surface,
    float                                         ratio,
    const std::function<void(Nerion::Isolated&)>* setup,
    bool                                          replace) {
    if (drawing_ || context_.abandoned() || surface.recordingContext() != &context_) {
        throw std::runtime_error("NerionView has no available submission context");
    }
    drawing_ = true;
    const Common::ScopeExit finish([&]() noexcept { drawing_ = false; });

    /*
     * Only an unleased surface is submitted here. Its color attachment is also the
     * sampled texture, and no previous UI picture can still reference this backing.
     */
    auto texture =
        SkSurfaces::GetBackendTexture(&surface, SkSurfaces::BackendHandleAccess::kDiscardWrite);

    /*
     * GetBackendTexture flushes Ganesh work touching this surface. The borrowed image pins
     * it until earlier sampling retires. Submit those commands on the shared queue without
     * flushing unrelated UI draws or waiting for GPU completion on the CPU.
     */
    if (!texture.isValid() || !context_.submit()) {
        throw std::runtime_error("NerionView could not submit the host texture handoff");
    }
    const auto backend = options_.host_.backend_;

    /*
     * A producer error can also leave GL bindings changed. Invalidate Ganesh's virtual state
     * on every exit, including initialization failure, without switching physical contexts.
     */
    const Common::ScopeExit restore([&]() noexcept {
        if (backend == Nerion::Backend::GLES) {
            context_.resetContext();
        }
    });
    if (!renderer_) {
        renderer_ = std::make_unique<Nerion::Isolated>(options_);
    }

    const auto                        entry = views_.find(&view);
    std::unique_ptr<Nerion::Isolated> candidate;
    if (entry == views_.end() || replace) {
        /*
         * Keep the previous renderer available until the replacement has produced a
         * sampleable frame. Setup and user painters can both fail on the first submission.
         */
        candidate = renderer_->CreateHostedPeer();
        candidate->SetTransparentBackground(true);
        if (setup) {
            (*setup)(*candidate);
        }
    }

    const Nerion::PixelSize size{surface.width(), surface.height()};
    Nerion::HostTexture     target;
#if defined(SK_METAL)
    GrMtlTextureInfo metal;
    if (backend == Nerion::Backend::METAL &&
        GrBackendTextures::GetMtlTextureInfo(texture, &metal)) {
        target = Nerion::HostTexture::Metal(metal.fTexture.get(), size);
    }
#endif
#if defined(NXR_HAS_GLES)
    GrGLTextureInfo gl;
    if (backend == Nerion::Backend::GLES && GrBackendTextures::GetGLTextureInfo(texture, &gl)) {
        target = Nerion::HostTexture::Gles(gl.fID, size);
    }
#endif
#if defined(NXR_HAS_VULKAN)
    GrVkImageInfo vk;
    if (backend == Nerion::Backend::VULKAN && GrBackendTextures::GetVkImageInfo(texture, &vk) &&
        (vk.fImageUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
        target = Nerion::HostTexture::Vulkan(vk.fImage, size);

        /*
         * Retain this exact backing until the producer fence signals, even if the UI drops
         * the view before Ganesh records a consumer command.
         */
        surface.ref();
        target.lifetime_ = std::shared_ptr<const SkSurface>(
            &surface, [](const SkSurface* owner) { owner->unref(); });
    }
#endif
#if defined(NXR_HAS_D3D12) && defined(SK_DIRECT3D)
    /*
     * A Windows build can include several backends. Export the tracked D3D12 state
     * only when that backend owns the view.
     */
    if (backend == Nerion::Backend::D3D12) {
        const auto d3d = Nerion::Detail::D3D::GetSkiaTextureInfo(texture);
        if (d3d.fResource.get()) {
            /*
             * Restore Ganesh's previous state on its direct queue. Retain the
             * backing for the producer independently of the consumer image.
             */
            target = Nerion::HostTexture::D3D12(
                d3d.fResource.get(), size, static_cast<std::uint32_t>(d3d.fResourceState));
            surface.ref();
            target.lifetime_ = std::shared_ptr<const SkSurface>(
                &surface, [](const SkSurface* owner) { owner->unref(); });
        }
    }
#endif
    if (!target.handle_) {
        throw std::runtime_error("NerionView could not export a compatible window texture");
    }
    auto& logical = candidate ? *candidate : *entry->second;
    logical.RenderToTexture(root ? *root : logical.Root(), target, ratio);
#if defined(NXR_HAS_VULKAN)
    if (backend == Nerion::Backend::VULKAN) {
        GrBackendTextures::SetVkImageLayout(&texture, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
#endif
    const auto origin =
        backend == Nerion::Backend::GLES ? kBottomLeft_GrSurfaceOrigin : kTopLeft_GrSurfaceOrigin;
    const auto info = surface.imageInfo();

    /*
     * Ganesh calls the release callback even when wrapping fails. Queued UI work and
     * recorded pictures keep this same texture pinned without copying its pixels.
     */
    surface.ref();
    auto image = SkImages::BorrowTextureFrom(
        &context_,
        texture,
        origin,
        info.colorType(),
        info.alphaType(),
        info.refColorSpace(),
        [](void* owner) { static_cast<SkSurface*>(owner)->unref(); },
        &surface);
    if (!image) {
        throw std::runtime_error("Could not sample the NerionView output");
    }
    if (candidate) {
        views_.insert_or_assign(&view, std::move(candidate));
    }
    return image;
}
}

#endif
