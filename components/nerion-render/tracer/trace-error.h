/**
 * @file trace-error.h
 * @brief Stable machine-readable terminal errors for trace jobs.
 */

#ifndef NXR_RENDER_TRACER_TRACE_ERROR_H
#define NXR_RENDER_TRACER_TRACE_ERROR_H

namespace XOS::Nerion {

/**
 * @brief Error category accompanying a terminal trace diagnostic.
 */
enum class TraceError {
    /**
     * @brief No error. Cancellation is reported separately.
     */
    NONE,
    /**
     * @brief Invalid sampling, tile, camera or selection inputs.
     */
    INVALID_INPUT,
    /**
     * @brief The compiled adapter has no compatible driver or runtime device.
     */
    BACKEND_UNAVAILABLE,
    /**
     * @brief The selected backend-local GPU index could not be resolved.
     */
    DEVICE_UNAVAILABLE,
    /**
     * @brief The adapter could not create or execute the requested GPU work.
     */
    DEVICE_FAILURE,
    /**
     * @brief Input or output exceeded a backend-independent geometry or buffer limit.
     */
    RESOURCE_LIMIT,
    /**
     * @brief The render could not allocate required memory.
     */
    OUT_OF_MEMORY,
    /**
     * @brief Another failure occurred while capturing or rendering the scene.
     */
    RENDER_FAILED,
    /**
     * @brief No selected GPU can integrate the requested scene and render settings.
     */
    INTEGRATION_UNAVAILABLE,
    /**
     * @brief A selected GPU was reset, disconnected or lost during execution.
     */
    DEVICE_LOST,
    /**
     * @brief The accumulated or resolved radiance contained a non-finite value.
     */
    NUMERICAL_FAILURE,
    /**
     * @brief The requested tracer or backend is absent from this system build.
     */
    UNSUPPORTED,
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_ERROR_H
