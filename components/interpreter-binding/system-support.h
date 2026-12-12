/**
 * @file system-support.h
 * @brief Declares platform support for built-in JavaScript extensions.
 */

#ifndef COMPONENTS_INTERPRETER_BINDING_SYSTEM_SUPPORT_H
#define COMPONENTS_INTERPRETER_BINDING_SYSTEM_SUPPORT_H

#include "../../common/types/system-support.h"

namespace XOS::InterpreterBinding {

/**
 * @brief Query extension availability without creating a context or initializing an engine.
 * @return SUPPORTED when the interpreter backend is available, otherwise UNSUPPORTED.
 */
[[nodiscard]] SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::InterpreterBinding

#endif  // COMPONENTS_INTERPRETER_BINDING_SYSTEM_SUPPORT_H
