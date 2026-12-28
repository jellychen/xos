/**
 * @file source.h
 * @brief Emit standalone C++20 for LLVM loop optimization.
 */

#ifndef PARALLIX_BACKEND_CPU_JIT_LLVM_SOURCE_H
#define PARALLIX_BACKEND_CPU_JIT_LLVM_SOURCE_H

#include "../../core/dispatch.h"

namespace XOS::Parallix::CppJitLlvm {

/**
 * @brief Generate a C++ loop for a half-open range of lanes.
 * @param kernel Validated graph with physical addressing.
 * @return Source for a native compute_main entry.
 * @throws std::invalid_argument For an unsupported graph.
 */
[[nodiscard]] std::string Generate(const Kernel& kernel);

}  // namespace XOS::Parallix::CppJitLlvm

#endif
