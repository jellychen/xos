/**
 * @file trace-platform.h
 * @brief Platform and CPU capability discovery shared by tracer entry points.
 */

#ifndef NXR_TRACER_TRACE_PLATFORM_H
#define NXR_TRACER_TRACE_PLATFORM_H

#include "trace-capabilities.h"

#include <functional>

namespace XOS::Nerion::Detail {

/**
 * @brief Read platform information without opening graphics APIs.
 * @return OS and scheduling information, with graphics adapters left to the caller.
 */
[[nodiscard]] TraceCapabilities ReadTracePlatform();

/**
 * @brief Return the logical CPU capacity available to this process.
 * @return At least one worker, with one used for cooperative builds.
 */
[[nodiscard]] unsigned TraceLogicalProcessors() noexcept;

/**
 * @brief Fill OS information using the selected platform implementation.
 * @param capabilities Destination for OS identity and scheduling requirements.
 */
void ReadTracePlatformIdentity(TraceCapabilities& capabilities);

/**
 * @brief Defer work on the Emscripten event loop in a single-threaded build.
 * @param work Owned operation to run later on the submitting event loop.
 */
void ScheduleTraceEventLoop(std::function<void()>&& work);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_TRACER_TRACE_PLATFORM_H
