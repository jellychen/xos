/**
 * @file trace-initialization.h
 * @brief Result of an asynchronous runtime-device initialization.
 */

#ifndef NXR_RENDER_TRACER_TRACE_INITIALIZATION_H
#define NXR_RENDER_TRACER_TRACE_INITIALIZATION_H

#include "trace-device-info.h"
#include "trace-error.h"

#include <optional>

namespace XOS::Nerion {

/**
 * @brief Device that passed backend initialization and a minimal tracing dispatch.
 */
struct TraceInitialization {
    /**
     * @brief Selected runtime device, present after successful initialization.
     */
    std::optional<TraceDeviceInfo> device_;

    /**
     * @brief Structured error and diagnostic when device setup could not complete.
     */
    TraceError  error_code_{};
    std::string error_;

    /**
     * @brief Whether cancellation was observed before completion.
     */
    bool cancelled_{};

    /**
     * @brief Test whether device initialization completed successfully.
     * @return True when the selected device passed the runtime probe.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return !cancelled_ && error_code_ == TraceError::NONE && device_.has_value();
    }
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_INITIALIZATION_H
