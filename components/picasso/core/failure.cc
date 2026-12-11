/**
 * @file failure.cc
 * @brief Installs and invokes the optional exception-free fault handler.
 */

#include "failure.h"

#include <atomic>
#include <cstdlib>

namespace XOS::Picasso {

namespace {

/**
 * @brief Fault callback shared by callers using an exception-free build.
 */
std::atomic<FatalErrorHandler> fatal_handler(nullptr);

}

/**
 * @brief Records the firmware handler used on a fatal validation failure.
 * @param handler Callback, or null for abort.
 */
void SetFatalErrorHandler(FatalErrorHandler handler) noexcept {
    fatal_handler.store(handler, std::memory_order_release);
}

namespace Detail {

/**
 * @brief Invokes the registered handler and prevents execution from continuing after failure.
 * @param message Diagnostic text.
 */
void ReportFatalError(const char* message) noexcept {
    if (const auto handler = fatal_handler.load(std::memory_order_acquire)) {
        handler(message);
    }
    std::abort();
}

}

}
