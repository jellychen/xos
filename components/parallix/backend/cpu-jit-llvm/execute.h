/**
 * @file execute.h
 * @brief Bind the runtime Clang compiler and execute native CPU loops.
 */

#ifndef PARALLIX_BACKEND_CPU_JIT_LLVM_EXECUTE_H
#define PARALLIX_BACKEND_CPU_JIT_LLVM_EXECUTE_H

#include "../../core/driver.h"

namespace XOS::Parallix::CppJitLlvm {

/**
 * @brief Discover the host target when a Clang executable is present.
 * @return One host entry or an empty list. Compilation errors are reported at launch.
 */
[[nodiscard]] std::vector<std::string> DeviceNames();

/**
 * @brief Create a synchronous native executor with a device-local module cache.
 * @param ordinal Zero for the host processor.
 * @return A callable owning its compiler selection and sharing compiled modules.
 * @throws std::invalid_argument If the device or compiler is unavailable.
 */
[[nodiscard]] Detail::Submit Create(std::uint32_t ordinal);

}  // namespace XOS::Parallix::CppJitLlvm

#endif
