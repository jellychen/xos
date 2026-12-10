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
 */
NerionHost::NerionHost(GrDirectContext& context, Nerion::IsolatedOptions options)
    : context_(context), options_(std::move(options)) {
    options_.transparent_background_ = true;
    hosts.push_back(this);
}

/**
 * @brief Retire the producer while the native renderer can still service its commands.
 */
NerionHost::~NerionHost() {
    std::erase(hosts, this);
}

/**
 * @brief Look up the actual tile replay device, even when several windows are painting.
 */
NerionHost* NerionHost::Find(const GrDirectContext* context) noexcept {
    for (auto* host : hosts) {
        if (&host->context_ == context) {
            return host;
        }
    }
    return nullptr;
}

/**
 * @brief Match the native producer's channel order and texture origin.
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
 */
sk_sp<SkImage> NerionHost::Draw(const Nerion::View& root, SkSurface& surface, float ratio) {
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
        /*
         * The borrowed Skia image advertises sRGB. Encode the composed linear RGB once
         * before publishing it. Use floating-point intermediates when renderable so dark
         * skin does not lose precision before conversion. Alpha stays linear on either path.
         */
        renderer_->UseDisplayOutput();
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
    if (!target.handle_) {
        throw std::runtime_error("NerionView could not export a compatible window texture");
    }
    renderer_->RenderToTexture(root, target, ratio);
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
    return SkImages::BorrowTextureFrom(
        &context_,
        texture,
        origin,
        info.colorType(),
        info.alphaType(),
        info.refColorSpace(),
        [](void* owner) { static_cast<SkSurface*>(owner)->unref(); },
        &surface);
}

}

#endif
