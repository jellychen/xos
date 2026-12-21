/**
 * @file trace-support.h
 * @brief Device-free path tracing support query for full and minimal Nerion packages.
 */

#ifndef NXR_RENDER_TRACER_TRACE_SUPPORT_H
#define NXR_RENDER_TRACER_TRACE_SUPPORT_H

#include "trace-backend.h"

#include "common/types/system-support.h"

namespace XOS::Nerion {

/**
 * @brief Check whether the current package implements the requested tracing backend.
 * @param backend AUTO selects a GPU at runtime. CPU tracing requires explicit selection.
 * @return UNSUPPORTED for absent backends, unknown values and support-only builds.
 * @details No graphics SDK, driver, runtime or C++ standard library is needed for this query.
 *          In a full build, use Tracer::CheckBackend to probe actual devices.
 */
[[nodiscard]] XOS::SystemSupport GetTraceSupport(
    TraceBackend backend = TraceBackend::AUTO) noexcept;

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_SUPPORT_H
