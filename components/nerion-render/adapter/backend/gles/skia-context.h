/**
 * @file skia-context.h
 * @brief Creates Skia on the active GLES command stream and wraps NXR framebuffers.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_SKIA_CONTEXT_H
#define NXR_RENDER_ADAPTER_GLES_SKIA_CONTEXT_H

#include "api.h"
#include "render-target.h"
#include "../../pass/skia-pass.h"

#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Validate Ganesh entry points against the renderer's current EGL context.
 * @param api Loaded functions for the active EGL provider.
 * @return Validated interface, or null when the SDK or driver cannot support GLES Ganesh.
 */
[[nodiscard]] sk_sp<const GrGLInterface> AssembleGlesSkiaInterface(GlesApi& api);

/**
 * @brief Create Ganesh on the renderer's physical context at the first Skia paint.
 * @param interface Validated functions for the physical context currently bound to this thread.
 * @return Owning reference to the new Ganesh GPU context.
 * @throws std::runtime_error When Ganesh cannot create a context for the backend.
 */
[[nodiscard]] sk_sp<GrDirectContext> CreateGlesSkiaContext(sk_sp<const GrGLInterface> interface);

/**
 * @brief Flush one Skia view into an NXR framebuffer before the caller submits the batch.
 */
void PaintGlesSkia(GrDirectContext& context, const GlesRenderTarget& target, const SkiaPass& pass);

}  // namespace XOS::Nerion::Detail
#endif
