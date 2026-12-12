/**
 * @file binding-access.h
 * @brief Engine-independent operations used by built-in interpreter extensions.
 */

#ifndef COMPONENTS_INTERPRETER_BINDING_ACCESS_H
#define COMPONENTS_INTERPRETER_BINDING_ACCESS_H

#include "interpreter.h"

#include <span>

namespace XOS::Interpreter::Detail {

/**
 * @brief Receives a method name and log text borrowed for one call.
 */
using BindingObserver = std::function<void(std::string_view, std::string_view)>;

/**
 * @brief Check for a global that would collide with an extension.
 * @param interpreter Current interpreter.
 * @param name Global property name.
 * @return True if the global has an own property with this name.
 */
[[nodiscard]] bool HasOwnGlobal(Interpreter& interpreter, std::string_view name);

/**
 * @brief Publish logging methods while forwarding their original JS arguments.
 * @param interpreter Current interpreter.
 * @param name Global object to extend.
 * @param methods Names to observe.
 * @param observer Receives formatted arguments after the original method runs.
 */
void ObserveGlobalMethods(
    Interpreter&                      interpreter,
    std::string_view                  name,
    std::span<const std::string_view> methods,
    BindingObserver                   observer);

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_BINDING_ACCESS_H
