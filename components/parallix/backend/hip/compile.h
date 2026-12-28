/**
 * @file compile.h
 * @brief Compile a kernel into a ROCm code object with HIPRTC.
 */

#ifndef PARALLIX_BACKEND_HIP_COMPILE_H
#define PARALLIX_BACKEND_HIP_COMPILE_H

#include "../../core/dispatch.h"

namespace XOS::Parallix::Hip {

/**
 * @brief Compile a specialization for a concrete AMD GPU architecture.
 * @param kernel Frozen program in physical memory order.
 * @param architecture Target identifier, such as gfx942, including any feature suffixes.
 * @return Owned code object for hipModuleLoadData.
 * @throws std::invalid_argument For an empty architecture or unsupported graph.
 * @throws std::runtime_error On compiler failure.
 */
[[nodiscard]] std::vector<char> Compile(const Kernel& kernel, std::string_view architecture);

}  // namespace XOS::Parallix::Hip

#endif
