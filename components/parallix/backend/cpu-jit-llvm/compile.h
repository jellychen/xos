/**
 * @file compile.h
 * @brief Compile and load optimized host code on demand.
 */

#ifndef PARALLIX_BACKEND_CPU_JIT_LLVM_COMPILE_H
#define PARALLIX_BACKEND_CPU_JIT_LLVM_COMPILE_H

#include "source.h"

#include <memory>

namespace XOS::Parallix::CppJitLlvm {

/**
 * @brief Execute a lane range with arrays, packed arguments and both inverse-error precisions.
 */
using Entry = void(
    unsigned int,
    unsigned int,
    void* const*,
    const unsigned int*,
    float (*)(float, bool) noexcept,
    double (*)(double, bool) noexcept);

/**
 * @brief Compile a graph once for the current host using the LLVM optimizer.
 * @param kernel Kernel with physical array addressing.
 * @param compiler Absolute clang++ path fixed when the executor was created.
 * @return Callable entry retaining its module until the last reference is released.
 * @throws std::runtime_error For compilation, temporary storage or loading failure.
 */
[[nodiscard]] std::shared_ptr<Entry> Compile(const Kernel& kernel, const std::string& compiler);

}  // namespace XOS::Parallix::CppJitLlvm

#endif
