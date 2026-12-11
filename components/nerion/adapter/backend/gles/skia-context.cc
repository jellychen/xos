/**
 * @file skia-context.cc
 * @brief Skia Ganesh integration for ANGLE and system GLES.
 */

#include "skia-context.h"
#include "../../skia/paint.h"

#include "include/core/SkColorSpace.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLAssembleInterface.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"

#include <stdexcept>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve and validate Ganesh entry points while the renderer's physical context is current.
 * @param api Loaded EGL and GLES entry points for the context already current on this thread.
 * @return Validated interface, or null when GLES Ganesh is unavailable.
 */
sk_sp<const GrGLInterface> AssembleGlesSkiaInterface(GlesApi& api) {
    // Resolve against NXR's loaded provider, which may differ from the host's platform GL.
    const auto get = [](void* user, const char* name) -> GrGLFuncPtr {
        const auto& provider = *static_cast<const GlesApi*>(user);
        return reinterpret_cast<GrGLFuncPtr>(provider.Resolve(name));
    };
    auto interface = GrGLMakeAssembledGLESInterface(&api, get);
    if (interface && interface->validate()) {
        return interface;
    }
    return nullptr;
}

/**
 * @brief Create Ganesh on the renderer's physical context at the first Skia paint.
 * @param interface Validated functions for the physical context currently bound to this thread.
 * @return Owning reference to the new Ganesh GPU context.
 * @throws std::runtime_error When Ganesh cannot create a context for the backend.
 */
sk_sp<GrDirectContext> CreateGlesSkiaContext(sk_sp<const GrGLInterface> interface) {
    /*
     * MakeGL(nullptr) can select the platform's desktop GL provider. Its texture names
     * do not identify the images in the EGL context borrowed from the window.
     */
    if (!interface) {
        throw std::runtime_error(
            "Skia Ganesh requires a GLES interface from the current EGL provider");
    }
    auto context = GrDirectContexts::MakeGL(std::move(interface));
    if (!context) {
        throw std::runtime_error("Creating the Skia GLES context failed");
    }
    return context;
}

/**
 * @brief Flush one Skia view into an NXR framebuffer before the caller submits the batch.
 * @param context Ganesh context bound to the current EGL context.
 * @param target Destination selected for this pass.
 * @param pass Recorded pass data, including the view bounds and render settings.
 */
void PaintGlesSkia(GrDirectContext& context, const GlesRenderTarget& target, const SkiaPass& pass) {
    // The backend owns this texture-backed FBO. Skia borrows it for the scoped paint.
    const GrGLFramebufferInfo native{
        target.framebuffer_, static_cast<GrGLenum>(target.hdr_ ? GL_RGBA16F : GL_RGBA8)};
    const auto wrapped =
        GrBackendRenderTargets::MakeGL(target.size_.width_, target.size_.height_, 0, 0, native);
    const auto colorType = target.hdr_ ? kRGBA_F16_SkColorType : kRGBA_8888_SkColorType;
    auto       surface   = SkSurfaces::WrapBackendRenderTarget(
        &context,
        wrapped,
        kBottomLeft_GrSurfaceOrigin,
        colorType,
        SkColorSpace::MakeSRGBLinear(),
        nullptr);
    if (!surface) {
        throw std::runtime_error("Wrapping the GLES Skia view framebuffer failed");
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
