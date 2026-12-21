/**
 * @file renderer.cc
 * @brief Dispatch the current scene without changing a requested device or integrator.
 */

#include "renderer.h"
#include "tracer/trace-exception.h"
#include "tracer/trace-frame.h"
#include "tracer/trace-frame-cache.h"

#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Allocate an empty resource slot without probing graphics devices.
 */
Renderer::Renderer() : cache_(std::make_shared<Detail::TraceFrameCache>()) {
}

/**
 * @brief Drop this renderer's reference to the previously uploaded scene.
 */
void Renderer::ClearCache() {
    cache_ = std::make_shared<Detail::TraceFrameCache>();
}

/**
 * @brief Request the asynchronous device probe before consulting WebGPU availability.
 * @param completion Receives the discovered inventory on the worker or host event loop.
 * @throws std::invalid_argument For missing completion or scheduling callbacks.
 */
void Renderer::GetCapabilitiesAsync(std::function<void(TraceCapabilities)> completion) {
    Tracer::GetCapabilitiesAsync(std::move(completion));
}

/**
 * @brief Capture the scene now and deliver completion through the selected native scheduler.
 * @param scene Borrowed live scene.
 * @param camera Active camera to snapshot.
 * @param callbacks Callables copied into the job until completion.
 * @return Shared cancellation handle.
 * @throws std::invalid_argument For a missing callback.
 * @throws std::system_error When a native worker cannot start.
 */
TraceStopSource Renderer::RenderAsync(
    const Scene&          scene,
    const Camera&         camera,
    const TraceCallbacks& callbacks) const {
    return Tracer::RenderAsync(scene, camera, options_, callbacks);
}

/**
 * @brief Wait for one complete frame and convert setup failures to structured diagnostics.
 * @param scene Scene borrowed during synchronous submission.
 * @param camera Lens and pose borrowed during submission.
 * @return Owned pixels or the terminal error.
 */
TraceResult Renderer::Render(const Scene& scene, const Camera& camera) const {
    TraceResult failure;
    failure.backend_ = options_.backend_;
    try {
#if NXR_RENDER_TRACER_COOPERATIVE
        /*
         * Waiting on the browser or WASI event loop would deadlock the scheduled render.
         */
        throw Detail::TraceException{
            TraceError::UNSUPPORTED, "Use Renderer::RenderAsync on a cooperative event loop"};
#else
        return Detail::RenderTraceFrame(scene, camera, options_, cache_.get());
#endif
    } catch (const Detail::TraceException& error) {
        failure.error_code_ = error.code_;
        failure.error_      = error.what();
    } catch (const std::invalid_argument& error) {
        failure.error_code_ = TraceError::INVALID_INPUT;
        failure.error_      = error.what();
    } catch (const std::exception& error) {
        failure.error_code_ = TraceError::RENDER_FAILED;
        failure.error_      = error.what();
    }
    return failure;
}

}
