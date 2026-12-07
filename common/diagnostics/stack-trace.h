/**
 * @file stack-trace.h
 * @brief Captures raw stack addresses into caller-provided storage.
 */

#ifndef COMMON_DIAGNOSTICS_STACK_TRACE_H
#define COMMON_DIAGNOSTICS_STACK_TRACE_H

#include "../types/result.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <system_error>

namespace XOS::Common {

/**
 * @brief Capture native return addresses with an explicit availability result.
 * @param output Caller-owned buffer for captured addresses.
 * @param skip Additional caller frames to omit.
 * @return Number of written addresses, or operation_not_supported if no native unwinder
 *         is available on this build.
 * @details The native unwinder may allocate or load libraries during capture.
 */
[[nodiscard]] Result<std::size_t, std::errc> TryCaptureStackTrace(
    std::span<std::uintptr_t> output,
    std::size_t               skip = 0) noexcept;

/**
 * @brief Capture native return addresses on the current thread.
 * @param output Caller-owned buffer for captured addresses.
 * @param skip Additional caller frames to omit, counting from this function's caller.
 * @return Number of written addresses, or zero when native unwinding is unavailable.
 * @details At most 128 stack entries are retrieved before skipping. The native unwinder may
 *          allocate or load libraries, so this API is unsuitable for asynchronous signal handlers.
 */
[[nodiscard]] std::size_t CaptureStackTrace(
    std::span<std::uintptr_t> output,
    std::size_t               skip = 0) noexcept;

}  // namespace XOS::Common

#endif  // COMMON_DIAGNOSTICS_STACK_TRACE_H
