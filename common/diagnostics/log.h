/**
 * @file log.h
 * @brief Publishes diagnostics with call-site source information.
 */

#ifndef COMMON_DIAGNOSTICS_LOG_H
#define COMMON_DIAGNOSTICS_LOG_H

#include "log-level.h"
#include "source-location.h"

#include <string_view>

namespace XOS::Common {

/**
 * @brief Synchronous callback receiving a borrowed message and source information.
 * @details A sink can be called from multiple threads. It must remain callable while
 *          installed and until calls already in progress have completed.
 */
using LogSink = void (*)(LogLevel, std::string_view, SourceLocation) noexcept;

/**
 * @brief Replace the diagnostic callback atomically.
 * @param sink New callback or nullptr to restore stderr output.
 * @return Previous callback, or nullptr when stderr was active.
 */
LogSink SetLogSink(LogSink sink) noexcept;

/**
 * @brief Set the minimum severity delivered to the active sink.
 * @param level Lowest severity to emit. Fatal diagnostics are always eligible.
 * @return Previous minimum severity.
 */
LogLevel SetMinimumLogLevel(LogLevel level) noexcept;

/**
 * @brief Check if a diagnostic should be built before evaluating its message.
 * @param level Requested severity.
 * @return True if the currently configured threshold permits the level.
 */
[[nodiscard]] bool IsLogEnabled(LogLevel level) noexcept;

/**
 * @brief Deliver a diagnostic synchronously using the active sink.
 * @param level Severity of the diagnostic.
 * @param message Borrowed message, valid only for the duration of the call.
 * @param location Originating source location. Defaults to the caller.
 * @details Reentrant calls from a sink go directly to stderr.
 */
void Log(
    LogLevel         level,
    std::string_view message,
    SourceLocation   location = SourceLocation::current()) noexcept;

}  // namespace XOS::Common

#endif  // COMMON_DIAGNOSTICS_LOG_H
