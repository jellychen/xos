/**
 * @file skia-context.h
 * @brief Creates Skia on the active GLES command stream and wraps NXR framebuffers.
 */

#ifndef NXR_ADAPTER_GLES_SKIA_CONTEXT_H
#define NXR_ADAPTER_GLES_SKIA_CONTEXT_H

#include "api.h"
#include "render-target.h"
#include "../../pass/skia-pass.h"

#include "include/gpu/ganesh/GrDirectContext.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Bind Ganesh to the existing EGL provider while NXR's physical context is current.
 */
[[nodiscard]] sk_sp<GrDirectContext> CreateGlesSkiaContext(GlesApi& api);

/**
 * @brief Flush one Skia view into an NXR framebuffer before the caller submits the batch.
 */
void PaintGlesSkia(GrDirectContext& context, const GlesRenderTarget& target, const SkiaPass& pass);

}  // namespace XOS::Nerion::Detail
#endif
