/**
 * @file tracer.h
 * @brief Asynchronous path tracing of a Nerion scene.
 */

#ifndef NXR_TRACER_TRACER_H
#define NXR_TRACER_TRACER_H

#include "trace-callbacks.h"
#include "trace-cancellation.h"
#include "trace-capabilities.h"
#include "trace-initialization.h"
#include "trace-options.h"

#include <functional>
#include <optional>
#include <utility>

namespace XOS::Nerion {

class Camera;
class Scene;

/**
 * @brief Render a still image and deliver its terminal result through a worker callback.
 */
class Tracer final {
public:

    /**
     * @brief Allocate a document-local cache for repeated native render submissions.
     * @return Shared cache handle, or null when path tracing is disabled.
     */
    [[nodiscard]] static std::shared_ptr<TraceCache> CreateCache();

    /**
     * @brief Probe runtime adapter availability without requiring a scene.
     * @param backend Explicit adapter to check. AUTO reports whether automatic tracing can select
     * an adapter and a scheduler is only required on event-loop builds without a native one.
     * @return Build support, device availability and a diagnostic on failure.
     * @details This can briefly open graphics or compute devices. Actual renders can still fail
     * because of resource limits or a lost device.
     */
    [[nodiscard]] static TraceBackendSupport CheckBackend(TraceBackend backend);

    /**
     * @brief Check whether OIDN can identify the selected physical device.
     * @param device Descriptor returned by CheckBackend or GetCapabilities.
     * @return False when filtering would require a different device or a missing SDK.
     * @details This does not allocate image storage. Check TraceResult::denoised_
     *          after rendering because a driver or allocation may still fail.
     */
    [[nodiscard]] static bool SupportsDenoise(const TraceDeviceInfo& device);

    /**
     * @brief Query all backend statuses and identify the preferred automatic device.
     * @return Capabilities for the current runtime and build.
     * @see CheckBackend()
     */
    [[nodiscard]] static TraceCapabilities GetCapabilities();

    /**
     * @brief Discover runtimes whose adapter enumeration is asynchronous, including WebGPU.
     * @param completion Callback that receives the platform and device inventory.
     * @param schedule Host event-loop scheduler required by single-threaded WASI only.
     * @throws std::invalid_argument If a required callback is missing.
     */
    static void GetCapabilitiesAsync(
        std::function<void(TraceCapabilities)>            completion,
        const std::function<void(std::function<void()>)>& schedule = {});

    /**
     * @brief Warm and verify automatic or explicitly selected tracing hardware without a scene.
     * @param backend AUTO for hardware-first selection, or an explicit backend.
     * @param deviceIndex Backend-local index from the capability query, or no fixed GPU.
     * @param completion Callback receiving the initialized device, cancellation or structured
     * error.
     * @param schedule Host scheduler required by single-threaded WASI.
     * @return Cancellation handle for device initialization.
     * @details Verifies the selected device with a minimal render and warms its reusable shader
     * caches where supported.
     * Render submission still owns its job-specific buffers and acceleration structures.
     * A supplied scheduler must defer each task and invoke it once on the host event loop.
     * Native builds use a worker by default. If tracing is disabled at build time, the
     * unavailable result can be delivered immediately when no scheduler is supplied.
     */
    [[nodiscard]] static TraceStopSource InitializeAsync(
        TraceBackend                                      backend,
        std::optional<unsigned>                           deviceIndex,
        std::function<void(TraceInitialization)>          completion,
        const std::function<void(std::function<void()>)>& schedule = {});

    /**
     * @brief Initialize the best available backend and its preferred device.
     * @param completion Callback receiving the initialized device or failure.
     * @param schedule Host scheduler required by single-threaded WASI.
     * @return Cancellation handle for device initialization.
     */
    [[nodiscard]] static TraceStopSource InitializeAsync(
        std::function<void(TraceInitialization)>          completion,
        const std::function<void(std::function<void()>)>& schedule = {}) {
        return InitializeAsync(TraceBackend::AUTO, std::nullopt, std::move(completion), schedule);
    }

    /**
     * @brief Render on the preferred device with default sampling and tiling.
     * @param scene Scene borrowed until submission returns.
     * @param camera Camera borrowed until submission returns.
     * @param completion Callback receiving the image, cancellation or failure.
     * @return Shared cancellation handle.
     * @details A build with tracing disabled delivers the unavailable result immediately.
     * @see RenderAsync(const Scene&, const Camera&, const TraceOptions&, TraceCallbacks const&)
     */
    [[nodiscard]] static TraceStopSource RenderAsync(
        const Scene&                     scene,
        const Camera&                    camera,
        std::function<void(TraceResult)> completion) {
        return RenderAsync(scene, camera, TraceOptions{}, std::move(completion));
    }

    /**
     * @brief Capture the render state and start background path tracing.
     * @param scene Scene borrowed on the calling thread until this function returns.
     * @param camera Camera borrowed on the calling thread until this function returns.
     * @param options Per-image controls copied for the worker.
     * @param completion Owned callback invoked exactly once on a background thread, potentially
     * before this call returns. Marshal UI changes to the UI thread from this callback.
     * @return Cancellation source. Call request_stop() at any time after submission.
     * @details An in-flight GPU batch can finish before cancellation reaches the callback.
     * @code
     * TraceOptions options;
     * options.samples_per_pixel_ = 128;
     * options.max_bounces_ = 8;
     * options.denoise_ = true;
     * auto job = Tracer::RenderAsync(scene, camera, options, onComplete);
     * // When requested by the application:
     * job.request_stop();
     * @endcode
     * @throws std::invalid_argument If the callback is empty.
     * @throws std::system_error If the worker cannot start.
     * @details The caller can edit or destroy the scene after return. Keep application resources
     * captured by the callback alive until it completes. Callback exceptions are contained.
     */
    [[nodiscard]] static TraceStopSource RenderAsync(
        const Scene&                     scene,
        const Camera&                    camera,
        const TraceOptions&              options,
        std::function<void(TraceResult)> completion);
    /**
     * @brief Submit a render with optional per-SPP previews and host scheduling.
     * @param scene Scene borrowed until submission returns.
     * @param camera Camera borrowed until submission returns.
     * @param options Sampling, device and preview interval for this render.
     * @param callbacks Owned completion, optional progress and optional host scheduler.
     * @return Cancellation source shared with the render.
     * @details Native callbacks run on a render worker. Single-threaded Emscripten uses its event
     * loop unless a scheduler is supplied. Single-threaded WASI requires a supplied scheduler.
     * Callback exceptions are contained. A build with tracing disabled delivers the failure using
     * the supplied scheduler or immediately when it is absent.
     * @throws std::invalid_argument If the completion or a required host scheduler is missing.
     * @throws std::system_error If a native worker could not start.
     */
    [[nodiscard]] static TraceStopSource RenderAsync(
        const Scene&          scene,
        const Camera&         camera,
        const TraceOptions&   options,
        const TraceCallbacks& callbacks);
};

}  // namespace XOS::Nerion

#endif  // NXR_TRACER_TRACER_H
