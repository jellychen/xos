/**
 * @file source.h
 * @brief Generate kernel-language input to Intel's offline compiler.
 */

#ifndef PARALLIX_BACKEND_LEVEL_ZERO_SOURCE_H
#define PARALLIX_BACKEND_LEVEL_ZERO_SOURCE_H

#include "../../core/dispatch.h"

namespace XOS::Parallix::LevelZero {

/**
 * @brief Lower a physical scalar graph to a pointer-based Level Zero kernel.
 * @param kernel Frozen program.
 * @return Owned OpenCL C source for ocloc.
 * @throws std::invalid_argument For a graph with unsupported operations.
 */
[[nodiscard]] std::string Generate(const Kernel& kernel);

}  // namespace XOS::Parallix::LevelZero

#endif
