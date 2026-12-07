/**
 * @file skia-context.mm
 * @brief Metal interoperability for the GPU-backed Skia view.
 */

#include "skia-context.h"
#include "../../skia/paint.h"

#include "include/core/SkColorSpace.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/mtl/GrMtlBackendContext.h"
#include "include/gpu/ganesh/mtl/GrMtlBackendSurface.h"
#include "include/gpu/ganesh/mtl/GrMtlDirectContext.h"

#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Initialize Ganesh with the renderer's device and graphics queue.
 * @param device Native device used to create or submit graphics resources.
 * @param queue Native graphics command queue associated with the device.
 * @return A Ganesh context on the supplied device and queue.
 * @throws std::runtime_error When Ganesh cannot create a context for the backend.
 */
sk_sp<GrDirectContext> CreateMetalSkiaContext(id<MTLDevice> device, id<MTLCommandQueue> queue) {
    // Ganesh retains the same objects so its GPU work executes in queue order with NXR.
    GrMtlBackendContext native;
    native.fDevice.retain((__bridge const void*)device);
    native.fQueue.retain((__bridge const void*)queue);
    auto context = GrDirectContexts::MakeMetal(native);
    if (!context) {
        throw std::runtime_error("Creating the Skia Metal context failed");
    }
    return context;
}

/**
 * @brief Encode one offscreen Skia view directly into the compositor's texture.
 * @param context Ganesh context sharing the renderer's Metal device and command queue.
 * @param texture Destination Metal texture whose contents will be sampled by the compositor.
 * @param pass Recorded pass data, including the view bounds and render settings.
 */
void PaintMetalSkia(GrDirectContext& context, id<MTLTexture> texture, const SkiaPass& pass) {
    // Retain the exact attachment the compositor will sample.
    GrMtlTextureInfo native;
    native.fTexture.retain((__bridge const void*)texture);
    const auto target = GrBackendRenderTargets::MakeMtl(
        static_cast<int>(texture.width), static_cast<int>(texture.height), native);
    const auto colorType = texture.pixelFormat == MTLPixelFormatRGBA16Float
                               ? kRGBA_F16_SkColorType
                               : kBGRA_8888_SkColorType;
    auto       surface   = SkSurfaces::WrapBackendRenderTarget(
        &context,
        target,
        kTopLeft_GrSurfaceOrigin,
        colorType,
        SkColorSpace::MakeSRGBLinear(),
        nullptr);
    if (!surface) {
        throw std::runtime_error("Wrapping the Metal Skia view texture failed");
    }
    try {
        PaintSkiaSurface(*surface, pass);
    } catch (...) {
        context.flushAndSubmit(surface.get());
        throw;
    }
    context.flush(surface.get());
}

}  // namespace XOS::Nerion::Detail
