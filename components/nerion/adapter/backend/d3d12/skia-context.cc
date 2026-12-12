/**
 * @file skia-context.cc
 * @brief Compose D3D12 Skia layers through shared GPU textures and one direct queue.
 */

#include "skia-context.h"

#if defined(NXR_HAS_D3D12_SKIA)

#include "skia-interop.h"
#include "stream.h"
#include "target.h"
#include "../../pass/skia-pass.h"
#include "../../skia/paint.h"

#include "include/core/SkColorSpace.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Give Ganesh references to the same hardware device and direct queue.
 * @param stream Native render stream with its selected adapter and queue.
 */
SkiaContext::SkiaContext(const Stream& stream) {
    Check(
        stream.factory_->EnumAdapterByLuid(
            stream.device_->GetAdapterLuid(), IID_PPV_ARGS(&backend_.fAdapter)),
        "identify the Skia adapter");
    backend_.fDevice.retain(stream.device_.Get());
    backend_.fQueue.retain(stream.queue_.Get());
    context_ = MakeSkiaContext(backend_);
    if (!context_) {
        throw std::runtime_error("D3D12 could not initialize the Skia Ganesh context");
    }
}

/**
 * @brief Release the context after the encoder's wrappers, while the direct queue is still alive.
 */
SkiaContext::~SkiaContext() {
    /*
     * Match the Win32 host's Ganesh shutdown path. Release cached native objects
     * while the context and its allocator are intact, then let the ref count expire.
     */
    context_->releaseResourcesAndAbandonContext();
}

/**
 * @brief Let Ganesh recycle completed command allocators and release their image references.
 */
void SkiaContext::CollectCompleted() {
    context_->checkAsyncWorkCompletion();
}

/**
 * @brief Reuse the Skia wrapper while a View retains the same physical attachment.
 * @param target Resolved View color in COMMON, with its own native lifetime.
 * @return Borrowed surface kept by the target.
 */
SkSurface& SkiaContext::Surface(Target& target) {
    if (!target.skia_surface_) {
        /*
         * Ganesh takes its own COM reference. Both engines use the same color bits,
         * linear color space and top-left origin.
         */
        GrD3DTextureResourceInfo resource;
        resource.fResource.retain(target.color_.Get());
        resource.fResourceState = D3D12_RESOURCE_STATE_COMMON;
        resource.fFormat        = target.format_;
        resource.fLevelCount    = 1;

        const auto native = MakeSkiaRenderTarget(target.size_.width_, target.size_.height_, resource);
        const auto colorType = target.format_ == DXGI_FORMAT_R16G16B16A16_FLOAT
                                   ? kRGBA_F16_SkColorType
                                   : kRGBA_8888_SkColorType;
        target.skia_surface_ = SkSurfaces::WrapBackendRenderTarget(
            context_.get(),
            native,
            kTopLeft_GrSurfaceOrigin,
            colorType,
            SkColorSpace::MakeSRGBLinear(),
            nullptr);
        if (!target.skia_surface_) {
            throw std::runtime_error("D3D12 could not wrap the Skia View color attachment");
        }
    }
    return *target.skia_surface_;
}

/**
 * @brief Record painter callbacks and make the shared attachments available to Nerion.
 * @param passes Retained layers that are dirty in this frame.
 * @param targets Registry of prepared color attachments.
 */
void SkiaContext::Paint(std::span<const SkiaPass> passes, std::span<Target* const> targets) {
    /*
     * Resolve all wrappers before invoking callbacks so an allocation error does not
     * leave partially painted layers pending in the Ganesh context.
     */
    for (const auto& pass : passes) {
        static_cast<void>(Surface(*targets[pass.target_]));
    }
    try {
        for (const auto& pass : passes) {
            PaintSkiaSurface(*targets[pass.target_]->skia_surface_, pass);
        }
    } catch (...) {
        /*
         * A callback can throw after recording draws. Restore the native states before
         * propagating it so subsequent frames can safely render on this same queue.
         * The compositor rejects the staged View contents on this path.
         */
        static_cast<void>(Submit(passes, targets));
        throw;
    }
    if (!Submit(passes, targets)) {
        throw std::runtime_error("D3D12 could not submit the Skia View layers");
    }
}

/**
 * @brief Return the color resources to COMMON and issue one asynchronous Skia batch.
 * @param passes The surfaces that may have been touched by this frame's painters.
 * @param targets Registry owning the wrapped native attachments.
 * @return True when Ganesh has queued the commands.
 */
bool SkiaContext::Submit(std::span<const SkiaPass> passes, std::span<Target* const> targets) {
    /*
     * Ganesh Direct3D flushes kPresent surfaces to PRESENT, which is the same state
     * value as COMMON. Nerion can then transition each image from COMMON to shader
     * read and back without updating Ganesh's resource-state cache.
     */
    static_assert(D3D12_RESOURCE_STATE_PRESENT == D3D12_RESOURCE_STATE_COMMON);
    for (const auto& pass : passes) {
        context_->flush(
            targets[pass.target_]->skia_surface_.get(),
            SkSurfaces::BackendSurfaceAccess::kPresent,
            {});
    }
    return context_->submit();
}

}  // namespace XOS::Nerion::Detail::D3D

#endif
