/**
 * @file tracer.cc
 * @brief Reports build-time path-tracing availability without linking the integrator.
 */

#include "../tracer.h"

#include "../trace-platform.h"

#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Disabled builds never allocate acceleration storage.
 */
std::shared_ptr<TraceCache> Tracer::CreateCache() {
    return {};
}

namespace {

/**
 * @brief Reason reported when this build omits the offline renderer.
 */
constexpr auto kDisabled = "unsupported";

/**
 * @brief Deliver a disabled-build notification using the supplied callback scheduler.
 * @param report Notification operation.
 * @param schedule Optional application scheduler.
 */
void ScheduleDisabled(
    std::function<void()>                             report,
    const std::function<void(std::function<void()>)>& schedule) {
    auto deliver = [report = std::move(report)] {
        try {
            report();
        } catch (...) {
            // Application exceptions cannot escape a tracer callback.
        }
    };
    if (schedule) {
        schedule(std::move(deliver));
    } else {
        deliver();
    }
}

}  // namespace

/**
 * @brief Report that a build without the tracer cannot filter an image.
 * @param device Unused adapter descriptor.
 * @return Always false.
 */
bool Tracer::SupportsDenoise([[maybe_unused]] const TraceDeviceInfo& device) {
    return false;
}

/**
 * @brief Return the unavailable state of a requested trace backend.
 * @param backend Backend selected for the capability check.
 * @return Disabled backend and its diagnostic.
 */
TraceBackendSupport Tracer::CheckBackend(TraceBackend backend) {
    return {.backend_ = backend, .reason_ = kDisabled};
}

/**
 * @brief Report that there is no tracing device to select automatically.
 * @return Disabled automatic-selection capability.
 */
TraceCapabilities Tracer::GetCapabilities() {
    TraceCapabilities capabilities;
    capabilities.preferred_backend_         = TraceBackend::AUTO;
    capabilities.preferred_device_.backend_ = TraceBackend::AUTO;
    capabilities.backends_.reserve(Detail::kTraceBackends.size());
    for (const auto backend : Detail::kTraceBackends) {
        capabilities.backends_.push_back(CheckBackend(backend));
    }
    return capabilities;
}

/**
 * @brief Deliver disabled build capabilities through the supplied scheduler when present.
 * @param completion Capability consumer.
 * @param schedule Optional host task scheduler.
 */
void Tracer::GetCapabilitiesAsync(
    std::function<void(TraceCapabilities)>            completion,
    const std::function<void(std::function<void()>)>& schedule) {
    if (!completion) {
        throw std::invalid_argument("A tracer capability callback is required");
    }
    ScheduleDisabled(
        [completion = std::move(completion)] { completion(GetCapabilities()); }, schedule);
}

/**
 * @brief Return the disabled status through the initialization callback.
 * @param backend Unavailable tracing backend.
 * @param deviceIndex Unavailable device index.
 * @param completion Initialization callback.
 * @param schedule Optional host scheduler.
 * @return Cancellation handle for the deferred completion.
 */
TraceStopSource Tracer::InitializeAsync(
    [[maybe_unused]] TraceBackend                     backend,
    [[maybe_unused]] std::optional<unsigned>          deviceIndex,
    std::function<void(TraceInitialization)>          completion,
    const std::function<void(std::function<void()>)>& schedule) {
    if (!completion) {
        throw std::invalid_argument("A tracer initialization callback is required");
    }
    TraceStopSource source;
    auto            report = [completion = std::move(completion), stop = source.get_token()] {
        if (stop.stop_requested()) {
            completion(TraceInitialization{.cancelled_ = true});
        } else {
            completion(TraceInitialization{
                           .error_code_ = TraceError::UNSUPPORTED, .error_ = kDisabled});
        }
    };
    ScheduleDisabled(std::move(report), schedule);
    return source;
}

/**
 * @brief Report tracing availability through the completion-only overload.
 * @param scene Source scene.
 * @param camera Source camera.
 * @param options Requested tracing controls.
 * @param completion Requested completion callback.
 * @return Cancellation handle for the completion.
 */
TraceStopSource Tracer::RenderAsync(
    const Scene&                     scene,
    const Camera&                    camera,
    const TraceOptions&              options,
    std::function<void(TraceResult)> completion) {
    return RenderAsync(scene, camera, options, TraceCallbacks{.complete_ = std::move(completion)});
}

/**
 * @brief Deliver the disabled status through the render completion callback.
 * @param scene Source scene.
 * @param camera Source camera.
 * @param options Requested tracing controls.
 * @param callbacks Requested progress and completion callbacks.
 * @return Cancellation handle for the completion.
 * @throws std::invalid_argument If the completion callback is missing.
 */
TraceStopSource Tracer::RenderAsync(
    [[maybe_unused]] const Scene&        scene,
    [[maybe_unused]] const Camera&       camera,
    [[maybe_unused]] const TraceOptions& options,
    const TraceCallbacks&                callbacks) {
    if (!callbacks.complete_) {
        throw std::invalid_argument("Path tracing requires a completion callback");
    }
    TraceStopSource source;
    ScheduleDisabled(
        [completion = callbacks.complete_, stop = source.get_token()] {
            if (stop.stop_requested()) {
                completion(TraceResult{.cancelled_ = true});
            } else {
                completion(TraceResult{
                    .error_code_ = TraceError::UNSUPPORTED, .error_ = kDisabled});
            }
        },
        callbacks.schedule_);
    return source;
}

}  // namespace XOS::Nerion
