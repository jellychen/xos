/**
 * @file system-support.h
 * @brief Declares the JavaScript interpreter support query.
 */

#ifndef XOS_INTERPRETER_SYSTEM_SUPPORT_H
#define XOS_INTERPRETER_SYSTEM_SUPPORT_H

#include "../../common/types/system-support.h"

namespace XOS::Interpreter {

/**
 * @brief JavaScript implementation selected when building the interpreter library.
 */
enum class Backend {
    /**
     * @brief The target has no executable JavaScript engine.
     */
    UNSUPPORTED,
    /**
     * @brief V8 using the selected SDK or the system Node library.
     */
    V8,
    /**
     * @brief QuickJS-NG from the bundled sources or a compatible SDK.
     */
    QUICKJS,
};

/**
 * @brief Return the selected engine without starting a runtime.
 * @return Linked backend, or Backend::UNSUPPORTED if no engine is linked.
 */
[[nodiscard]] Backend GetBackend() noexcept;

/**
 * @brief Check the complete standalone script bytecode contract before opening a file.
 * @return True if this build can compile, load and execute compatible script bytecode.
 */
[[nodiscard]] bool SupportsBytecode() noexcept;

/**
 * @brief Query the JavaScript interpreter capabilities of the current system and build.
 * @details The query does not initialize an interpreter.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Interpreter

#endif  // XOS_INTERPRETER_SYSTEM_SUPPORT_H
