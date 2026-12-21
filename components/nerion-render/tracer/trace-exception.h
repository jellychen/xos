/**
 * @file trace-exception.h
 * @brief Internal typed exception for errors with a public trace category.
 */

#ifndef NXR_RENDER_TRACER_TRACE_EXCEPTION_H
#define NXR_RENDER_TRACER_TRACE_EXCEPTION_H

#include "trace-error.h"

#include <stdexcept>
#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Carries a structured trace failure from setup or execution to the callback.
 */
class TraceException final : public std::runtime_error {
public:

    /**
     * @brief Attach the public error code to the diagnostic.
     * @param code Trace failure category.
     * @param diagnostic Human-readable failure detail.
     */
    TraceException(TraceError code, const std::string& diagnostic)
        : std::runtime_error(diagnostic), code_(code) {
    }

    /**
     * @brief Error returned with the failed result.
     */
    TraceError code_;
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_EXCEPTION_H
