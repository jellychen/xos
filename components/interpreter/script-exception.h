/**
 * @file script-exception.h
 * @brief Describes an exception that escaped JavaScript execution.
 */

#ifndef COMPONENTS_INTERPRETER_SCRIPT_EXCEPTION_H
#define COMPONENTS_INTERPRETER_SCRIPT_EXCEPTION_H

#include <string>

namespace XOS::Interpreter {

/**
 * @brief Diagnostic data owned independently of the JavaScript context.
 */
struct ScriptException {
    /**
     * @brief Error kind and reason reported by V8.
     */
    std::string message_;

    /**
     * @brief Source name of the failing script, or the host operation when unavailable.
     */
    std::string source_name_;

    /**
     * @brief One-based source line, or zero when unavailable.
     */
    int line_ = 0;

    /**
     * @brief One-based UTF-16 source column, or zero when unavailable.
     */
    int column_ = 0;

    /**
     * @brief JavaScript stack trace text, empty when V8 cannot provide a string.
     */
    std::string stack_;
};

}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_SCRIPT_EXCEPTION_H
