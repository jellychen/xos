/**
 * @file msl.h
 * @brief Generate MSL source with a guarded one-dimensional entry point.
 */

#ifndef PARALLIX_BACKEND_METAL_MSL_H
#define PARALLIX_BACKEND_METAL_MSL_H

#include "../../core/dispatch.h"

namespace XOS::Parallix::Metal {

/**
 * @brief Generate MSL source with a guarded one-dimensional entry point.
 * @param kernel Frozen program, borrowed for this call.
 * @return Owned source with entry compute_main.
 * @throws std::invalid_argument If the target cannot lower this graph.
 */
[[nodiscard]] std::string Generate(const Kernel& kernel);

}  // namespace XOS::Parallix::Metal

#endif
