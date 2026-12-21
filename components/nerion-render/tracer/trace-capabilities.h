/**
 * @file trace-capabilities.h
 * @brief Host and runtime support for Nerion's still-image tracer.
 */

#ifndef NXR_RENDER_TRACER_TRACE_CAPABILITIES_H
#define NXR_RENDER_TRACER_TRACE_CAPABILITIES_H

#include "trace-backend-support.h"

#include <vector>

namespace XOS::Nerion {

/**
 * @brief Backend and scheduling capabilities of the current process.
 */
struct TraceCapabilities {
    /**
     * @brief First usable adapter in automatic selection order.
     */
    TraceBackend preferred_backend_{TraceBackend::CPU};

    /**
     * @brief Device associated with preferred_backend_ in automatic mode.
     */
    TraceDeviceInfo preferred_device_;

    /**
     * @brief OS name, release or kernel version when available, and executable architecture.
     */
    std::string system_name_, system_version_, architecture_;

    /**
     * @brief Recommended logical CPU worker count. Event-loop builds report one.
     */
    unsigned logical_processors_{1};

    /**
     * @brief Explicit backend statuses in automatic priority order.
     */
    std::vector<TraceBackendSupport> backends_;

    /**
     * @brief Whether RenderAsync can spawn a background worker without a host scheduler.
     */
    bool worker_threads_{};

    /**
     * @brief Whether the host must provide a task scheduler for asynchronous completion.
     */
    bool requires_scheduler_{};

    /**
     * @brief Whether Open Image Denoise support was compiled into this build.
     */
    bool denoise_compiled_{};
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_CAPABILITIES_H
