/**
 * @file compile.h
 * @brief Compile the Level Zero kernel dialect into SPIR-V with Intel ocloc.
 */

#ifndef PARALLIX_BACKEND_LEVEL_ZERO_COMPILE_H
#define PARALLIX_BACKEND_LEVEL_ZERO_COMPILE_H

#include "../../core/dispatch.h"

namespace XOS::Parallix::LevelZero {

/**
 * @brief Compile a pointer-based kernel for the Intel GPU frontend.
 * @param kernel Frozen graph.
 * @param target Device identifier accepted by ocloc.
 * @return Owned SPIR-V module with the Kernel execution model.
 * @throws std::invalid_argument For unsupported nodes or invalid target strings.
 * @throws std::runtime_error For compiler failures or malformed output.
 */
[[nodiscard]] std::vector<std::uint32_t> Compile(const Kernel& kernel, std::string_view target);

}  // namespace XOS::Parallix::LevelZero

#endif
