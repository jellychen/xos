/**
 * @file interpreter.h
 * @brief Supplies an empty context for extension registration in builds without an engine.
 */

#ifndef COMPONENTS_INTERPRETER_UNSUPPORTED_INTERPRETER_H
#define COMPONENTS_INTERPRETER_UNSUPPORTED_INTERPRETER_H

/**
 * @brief Only support queries and extension startup are available in this build.
 */
#define XOS_INTERPRETER_AVAILABLE 0

#include <components/interpreter/system-support.h>

namespace XOS::Interpreter {

/**
 * @brief Allows portable startup code to query and register extensions without a script engine.
 * @details Construction allocates no resources. Script execution requires an enabled backend.
 */
class Interpreter final {
public:

    /**
     * @brief Create an inactive context.
     */
    Interpreter() = default;

    /**
     * @brief Identify this build without starting an engine.
     * @return Backend::UNSUPPORTED for this inactive context.
     */
    [[nodiscard]] static Backend GetBackend() noexcept {
        return Backend::UNSUPPORTED;
    }

    /**
     * @brief Query the same bytecode capability as an active interpreter.
     * @return False when no engine is available.
     */
    [[nodiscard]] static bool SupportsBytecode() noexcept {
        return XOS::Interpreter::SupportsBytecode();
    }

    /**
     * @brief Check support for reading and writing a JS buffer in place.
     * @return True when GetBuffer can pin a writable fixed-length ArrayBuffer.
     */
    [[nodiscard]] static bool SupportsBufferAccess() noexcept {
        return XOS::Interpreter::SupportsBufferAccess();
    }

    /**
     * @brief Check support for sharing host-owned ArrayBuffer memory without copying.
     * @return True when ShareBuffer can use fixed host memory in this build.
     */
    [[nodiscard]] static bool SupportsSharedBuffer() noexcept {
        return XOS::Interpreter::SupportsSharedBuffer();
    }

    /**
     * @brief Create a sibling with the same unsupported backend.
     * @return An empty context for extension registration.
     */
    [[nodiscard]] Interpreter CreateContext() const noexcept {
        return Interpreter{};
    }

    /**
     * @brief Preserve the ownership contract of an interpreter.
     * @param other Context that cannot be copied.
     */
    Interpreter(const Interpreter& other) = delete;

    /**
     * @brief Prevent assignment from another interpreter.
     * @param other Context that cannot be assigned.
     * @return Unavailable assignment result.
     */
    Interpreter& operator=(const Interpreter& other) = delete;
};

}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_UNSUPPORTED_INTERPRETER_H
