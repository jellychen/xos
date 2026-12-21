/**
 * @file skia-context.h
 * @brief Hold a Ganesh context that paints compositor attachments on the D3D12 direct queue.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SKIA_CONTEXT_H
#define NXR_RENDER_ADAPTER_D3D12_SKIA_CONTEXT_H

#if defined(NXR_RENDER_HAS_D3D12_SKIA)

#include "graphics.h"

#include "include/gpu/ganesh/d3d/GrD3DBackendContext.h"

#include <span>

class GrDirectContext;
class SkSurface;

namespace XOS::Nerion::Detail {

struct SkiaPass;

namespace D3D {

class Stream;
struct Target;

/**
 * @brief Paint retained View colors and return them to COMMON before Nerion samples them.
 * @details Create lazily on the render thread. Destroy the wrapped targets before this context.
 */
class SkiaContext final {
public:

    /**
     * @brief Create Ganesh on the graphics queue used by Nerion and its host.
     * @param stream Device, adapter factory and direct queue for this renderer.
     * @throws std::runtime_error If Ganesh cannot initialize the native context.
     */
    explicit SkiaContext(const Stream& stream);

    /**
     * @brief Release Ganesh while the Direct3D device and queue are still alive.
     */
    ~SkiaContext();

    /**
     * @brief Recycle completed Ganesh submissions without waiting on the queue.
     * @details Call at frame boundaries, including frames that only sample retained layers.
     */
    void CollectCompleted();

    /**
     * @brief Paint and queue changed View layers in dependency order before the compositor list.
     * @param passes Paint callbacks, one per changed retained Skia attachment.
     * @param targets Encoder-owned target registry indexed by each pass.
     * @throws std::runtime_error If a texture cannot be wrapped or the GPU submission fails.
     */
    void Paint(std::span<const SkiaPass> passes, std::span<Target* const> targets);

private:

    /**
     * @brief Create or reuse a surface for the target's exact resolved color resource.
     * @param target Retained single-sample attachment in COMMON state.
     * @return Borrowed Ganesh surface, valid until the attachment is replaced.
     */
    SkSurface& Surface(Target& target);

    /**
     * @brief Flush layer transitions and submit asynchronously on the shared queue.
     * @param passes Full set of prepared Skia attachments in the current frame.
     * @param targets Encoder-owned target registry indexed by each pass.
     * @return True if Ganesh accepted the native work.
     */
    bool Submit(std::span<const SkiaPass> passes, std::span<Target* const> targets);

    /**
     * @brief Keep the backend handles alive through the destruction of the Ganesh context.
     */
    GrD3DBackendContext backend_;

    /**
     * @brief Persistent GPU resource cache and command allocator pool for Skia.
     */
    sk_sp<GrDirectContext> context_;
};

}  // namespace D3D
}  // namespace XOS::Nerion::Detail

#endif
#endif
