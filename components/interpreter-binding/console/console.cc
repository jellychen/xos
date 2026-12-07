/**
 * @file console.cc
 * @brief Connects V8 console methods to a configurable native output callback.
 */

#include "console.h"

#include <components/interpreter/interpreter.h>

#include <cstdio>
#include <mutex>
#include <utility>

namespace XOS::InterpreterBinding::Console {

namespace {

/**
 * @brief Builds and publishes the console while forwarding raw arguments to V8 for DevTools.
 */
constexpr std::string_view kInstallConsole = R"js(
    ({ write }) => {
        const original = globalThis.console ?? {};
        const descriptors = Object.getOwnPropertyDescriptors(original);
        const stringify = String;
        const { apply } = Reflect;
        const { map, join } = Array.prototype;

        function format(value) {
            try {
                return stringify(value);
            } catch {
                return '<unprintable>';
            }
        }

        for (const level of ['debug', 'log', 'info', 'warn', 'error']) {
            const nativeMethod = original[level];
            descriptors[level] = {
                configurable: true,
                enumerable: descriptors[level]?.enumerable ?? true,
                writable: true,
                value(...args) {
                    if (typeof nativeMethod === 'function') {
                        apply(nativeMethod, original, args);
                    }
                    write(level, apply(join, apply(map, args, [format]), [' ']));
                },
            };
        }

        // Publish once after all methods have been prepared.
        Object.defineProperty(globalThis, 'console', {
            configurable: false,
            writable: false,
            value: Object.create(Object.getPrototypeOf(original), descriptors),
        });
    }
)js";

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
 * @throws std::runtime_error If the console cannot be published.
 */
void Install(Interpreter::Interpreter& interpreter, Sink sink) {
    if (!sink) {
        sink = WriteToStream;
    }

    /**
     * @brief Installer and private callback object retained by the installed methods.
     */
    const auto install = interpreter.EvaluateObject(kInstallConsole, "interpreter-binding/console");
    const auto output  = interpreter.NewObject({
        {"write", std::move(sink)}
    });
    install.Call<void>(output);
}

}  // namespace XOS::InterpreterBinding::Console
