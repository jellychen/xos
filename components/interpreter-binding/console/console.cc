/**
 * @file console.cc
 * @brief Connects V8 console methods to a configurable native output callback.
 */

#include "console.h"

#include <components/interpreter/runtime.h>
#include <components/interpreter/value-conversion.h>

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
 * @brief Append one JavaScript argument as UTF-8 using JavaScript string conversion.
 * @param isolate Entered V8 isolate.
 * @param context Entered V8 context.
 * @param value Borrowed argument in the current handle scope.
 * @param message Destination for the converted text.
 */
void AppendArgument(
    v8::Isolate*           isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Value>   value,
    std::string&           message) {
    if (value->IsSymbol()) {
        /**
         * @brief Description is a string when present, including a valid empty string.
         */
        const auto description = value.As<v8::Symbol>()->Description(isolate);
        message += "Symbol(";
        if (description->IsString()) {
            message += Interpreter::Detail::ReadString(isolate, description.As<v8::String>());
        }
        message += ')';
        return;
    }

    /**
     * @brief Isolate formatting failures from user-defined string conversion methods.
     */
    v8::TryCatch          error(isolate);
    v8::Local<v8::String> text;
    if (value->ToString(context).ToLocal(&text)) {
        message += Interpreter::Detail::ReadString(isolate, text);
    } else if (error.HasTerminated()) {
        error.ReThrow();
        throw std::runtime_error("console argument conversion was terminated");
    } else {
        message += "<unprintable>";
    }
}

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

    Interpreter::Detail::Runtime::ShareFrom(interpreter)
        ->ObserveGlobalMethods(
            "console",
            kMethods,
            [sink = std::move(sink)](
                std::string_view level, const v8::FunctionCallbackInfo<v8::Value>& info) {
                /**
                 * @brief Context and formatted output borrowed by the sink during this call.
                 */
                auto* const isolate = info.GetIsolate();
                const auto  context = isolate->GetCurrentContext();
                std::string message;
                for (int index = 0; index < info.Length(); ++index) {
                    if (index != 0) {
                        message += ' ';
                    }
                    AppendArgument(isolate, context, info[index], message);
                }
                sink(level, message);
            });
}

}  // namespace XOS::InterpreterBinding::Console
