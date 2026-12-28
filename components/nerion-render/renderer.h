/**
 * @file renderer.h
 * @brief Configure a scene renderer and request a resolved linear and display frame.
 */

#ifndef NXR_NERION_RENDER_RENDERER_H
#define NXR_NERION_RENDER_RENDERER_H

#include "tracer/tracer.h"

#include <functional>
#include <memory>

namespace XOS::Nerion {

namespace Detail {
struct TraceFrameCache;
}

/**
 * @brief Reuse a renderer between frames, updating the scene and animation before each Render.
 */
class Renderer final {
public:

    /**
     * @brief Create an empty slot for a CPU tree or a native GPU worker.
     * @details Copies share this slot. Overlapping submissions use separate buffers.
     *          Only unchanged world-space triangles can reuse traversal data. Every frame
     *          runs the integrator with its current camera, materials and lights.
     */
    Renderer();

    /**
     * @brief Release retained tracing resources and start a new independent cache.
     * @details Other renderer copies keep ownership of their existing slot.
     */
    void ClearCache();

    /**
     * @brief Start on the CPU so headless hosts can render without a registered GPU.
     * @details Select AUTO for native GPU discovery or choose a specific backend.
     */
    TraceOptions options_{.backend_ = TraceBackend::CPU};

    /**
     * @brief Select the full frame dimensions for the next submission.
     * @param width Horizontal pixel count.
     * @param height Vertical pixel count.
     */
    void SetSize(int width, int height) noexcept {
        options_.size_ = {width, height};
    }

    /**
     * @brief Change the number of samples per pixel and maximum scattering depth.
     * @param samples Positive path count per pixel.
     * @param bounces Maximum scattering events. Zero keeps direct illumination.
     */
    void SetSampling(unsigned samples, unsigned bounces) noexcept {
        options_.samples_per_pixel_ = samples;
        options_.max_bounces_       = bounces;
    }

    /**
     * @brief Inspect the native devices before selecting an explicit backend.
     * @param backend Device family or AUTO.
     * @return Compiled support, available devices and diagnostic.
     */
    [[nodiscard]] static TraceBackendSupport CheckBackend(TraceBackend backend) {
        return Tracer::CheckBackend(backend);
    }

    /**
     * @brief Discover browser WebGPU adapters or enumerate native devices asynchronously.
     * @param completion Owned callback receiving the device inventory.
     * @throws std::invalid_argument For an empty callback or a host requiring a custom scheduler.
     */
    static void GetCapabilitiesAsync(std::function<void(TraceCapabilities)> completion);

    /**
     * @brief Submit a native or WebGPU frame without blocking the event loop.
     * @param scene Scene borrowed only until this call returns.
     * @param camera Lens and pose captured with the scene.
     * @param callbacks Completion, optional progress and optional WASI event scheduler.
     * @return Cancellation source retained independently of the scene or this renderer.
     * @throws std::invalid_argument For a missing callback.
     * @throws std::system_error When a native worker cannot start.
     */
    [[nodiscard]] TraceStopSource
    RenderAsync(const Scene& scene, const Camera& camera, const TraceCallbacks& callbacks) const;

    /**
     * @brief Render one frame synchronously on a host with worker threads.
     * @param scene Borrowed scene with current animation poses and lights.
     * @param camera Borrowed active camera.
     * @return Owned straight-alpha HDR and display pixels, or a diagnostic in error_.
     * @details Inspect denoised_ and denoise_error_ separately on native jobs. Applications
     * needing nonblocking execution can use Tracer::RenderAsync with the same options_.
     */
    [[nodiscard]] TraceResult Render(const Scene& scene, const Camera& camera) const;

private:

    /**
     * @brief Traversal data retained until replacement or the last renderer is released.
     */
    std::shared_ptr<Detail::TraceFrameCache> cache_;
};

}

#endif
