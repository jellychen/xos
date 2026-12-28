/**
 * @file trace-policy.h
 * @brief Translate GPU tracing failures into localized export status keys.
 */

#ifndef APP_SR3D_MODEL_TRACE_POLICY_H
#define APP_SR3D_MODEL_TRACE_POLICY_H

#include "components/nerion/tracer/trace-error.h"

#include <string_view>

namespace XOS::Sr3d::Detail {

/**
 * @brief Distinguish unavailable hardware from a scene rejected by a selected GPU.
 * @param error Terminal error delivered by the path tracer.
 * @param selected Whether a compatible adapter was selected before the failure.
 * @return Localization key for the export window.
 */
[[nodiscard]] constexpr std::string_view TraceFailureStatus(
    Nerion::TraceError error,
    bool               selected) noexcept {
    using E = Nerion::TraceError;
    switch (error) {
    case E::INTEGRATION_UNAVAILABLE: return selected ? "@renderUnsupported" : "@renderNoGpu";
    case E::BACKEND_UNAVAILABLE:
    case E::DEVICE_UNAVAILABLE:
    case E::UNSUPPORTED:             return "@renderNoGpu";
    case E::DEVICE_LOST:
    case E::DEVICE_FAILURE:          return "@renderGpuFailed";
    case E::RESOURCE_LIMIT:
    case E::OUT_OF_MEMORY:           return "@renderLimit";
    default:                         return "@renderFailed";
    }
}

}

#endif
