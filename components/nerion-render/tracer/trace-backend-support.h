/**
 * @file trace-backend-support.h
 * @brief Build and runtime capability of one trace adapter.
 */

#ifndef NXR_RENDER_TRACER_TRACE_BACKEND_SUPPORT_H
#define NXR_RENDER_TRACER_TRACE_BACKEND_SUPPORT_H

#include "trace-device-info.h"
#include "trace-support.h"

#include <string>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Status of an explicit tracing backend in the current process.
 */
struct TraceBackendSupport {
    /**
     * @brief Explicit backend being reported.
     */
    TraceBackend backend_{TraceBackend::CPU};

    /**
     * @brief Whether its code was built and whether a matching runtime device was found.
     */
    bool compiled_{}, available_{};

    /**
     * @brief Diagnostic when the adapter or a compatible device is unavailable.
     */
    std::string reason_;

    /**
     * @brief Compatible devices visible to this backend, in stable enumeration order.
     */
    std::vector<TraceDeviceInfo> devices_;

    /**
     * @brief Include the runtime device probe in the package support decision.
     * @return UNSUPPORTED when this adapter has no usable device in the current process.
     */
    [[nodiscard]] XOS::SystemSupport Support() const noexcept {
        return available_ ? SystemSupport::SUPPORTED : SystemSupport::UNSUPPORTED;
    }
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_BACKEND_SUPPORT_H
