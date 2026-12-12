/**
 * @file console.cc
 * @brief Connects JavaScript console methods to a configurable native output callback.
 */

#include "console.h"

#include "../../interpreter/binding-access.h"

#include <array>
#include <cstdio>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

namespace XOS::InterpreterBinding::Console {

namespace {

/**
 * @brief Console methods that also emit messages to the host.
 */
constexpr std::array<std::string_view, 5> kMethods{"debug", "log", "info", "warn", "error"};

/**
 * @brief Write a complete console line to the appropriate process stream.
 * @param level Console method name.
 * @param message UTF-8 line borrowed for this call.
 */
void WriteToStream(std::string_view level, std::string_view message) {
    /**
     * @brief Serializes output from interpreters on different threads.
     */
    static std::mutex outputMutex;

    /**
     * @brief Destination stream and lock held across both writes.
     */
    auto* const           stream = level == "warn" || level == "error" ? stderr : stdout;
    const std::lock_guard lock(outputMutex);
    std::fwrite(message.data(), 1, message.size(), stream);
    std::fputc('\n', stream);
}

}  // namespace

/**
 * @brief Install the logging adapter in the given JavaScript context.
 * @param interpreter Target context on the current thread.
 * @param sink Native output callback transferred into the context, or empty for standard streams.
 * @return SUPPORTED once the console methods are published.
 * @throws std::runtime_error If the console cannot be published.
 */
SystemSupport Install(Interpreter::Interpreter& interpreter, Sink sink) {
    if (!sink) {
        sink = WriteToStream;
    }

    Interpreter::Detail::ObserveGlobalMethods(interpreter, "console", kMethods, std::move(sink));
    return SystemSupport::SUPPORTED;
}

}  // namespace XOS::InterpreterBinding::Console
