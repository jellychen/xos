/**
 * @file compile.h
 * @brief Lower the scalar kernel IR to native asm register instructions.
 */

#ifndef PARALLIX_BACKEND_CPU_JIT_COMPILE_H
#define PARALLIX_BACKEND_CPU_JIT_COMPILE_H

#include "../../core/ir/kernel.h"

#include <asm/compiler.h>

namespace XOS::Parallix::CpuJit {

/**
 * @brief Generate one native loop over a nonempty worker range.
 * @param kernel Checked program with physical array addressing.
 * @return Executable code owning its entry point.
 * @throws std::runtime_error On native compilation failure.
 */
[[nodiscard]] ASM::Code Compile(const Kernel& kernel);

/**
 * @brief Optionally compile a dense map over a nonempty multiple of four lanes.
 * @return Entry taking byte offsets, bindings and unused scratch, or an empty owner.
 */
[[nodiscard]] ASM::Code CompileVector(const Kernel& kernel);

}  // namespace XOS::Parallix::CpuJit

#endif
