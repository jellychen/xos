/**
 * @file skia-context.h
 * @brief Creates a Skia device and wraps Metal textures owned by NXR.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_SKIA_CONTEXT_H
#define NXR_RENDER_ADAPTER_METAL_SKIA_CONTEXT_H

#include "../../pass/skia-pass.h"

#include "include/gpu/ganesh/GrDirectContext.h"
#import <Metal/Metal.h>

namespace XOS::Nerion::Detail {

/**
 * @brief Initialize Ganesh with the renderer's device and graphics queue.
 */
[[nodiscard]] sk_sp<GrDirectContext> CreateMetalSkiaContext(
    id<MTLDevice>       device,
    id<MTLCommandQueue> queue);

/**
 * @brief Encode one offscreen Skia view directly into the compositor's texture.
 */
void PaintMetalSkia(GrDirectContext& context, id<MTLTexture> texture, const SkiaPass& pass);

}  // namespace XOS::Nerion::Detail
#endif
