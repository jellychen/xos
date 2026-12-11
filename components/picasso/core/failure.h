/**
 * @file failure.h
 * @brief Error delivery for hosted and exception-free embedded builds.
 */

#ifndef XOS_PICASSO_CORE_FAILURE_H
#define XOS_PICASSO_CORE_FAILURE_H

#include <type_traits>

namespace XOS::Picasso {

/**
 * @brief Optional non-returning fault handler for exception-free configurations.
 */
using FatalErrorHandler = void (*)(const char* message) noexcept;

/**
 * @brief Installs a fault handler for library errors when exceptions are disabled.
 * @param handler The firmware fault handler, or null to restore the default abort behavior.
 */
void SetFatalErrorHandler(FatalErrorHandler handler) noexcept;

namespace Detail {

/**
 * @brief Calls the optional firmware handler and aborts if it returns.
 * @param message Diagnostic for the fatal error.
 */
[[noreturn]] void ReportFatalError(const char* message) noexcept;

/**
 * @brief Delivers a detected error under the configured exception policy.
 * @tparam Exception Error type used in exception-enabled builds.
 * @param message Diagnostic text.
 */
template <typename Exception>
[[noreturn]] void Fail(const char* message) {
#if defined(XOS_PICASSO_NO_EXCEPTIONS)
    ReportFatalError(message);
#else
    if constexpr (std::is_constructible_v<Exception, const char*>) {
        throw Exception(message);
    } else {
        throw Exception();
    }
#endif
}

}

}

#endif
