/**
 * @file wgsl.h
 * @brief Generate WGSL source with a guarded one-dimensional entry point.
 */

#ifndef PARALLIX_BACKEND_WEBGPU_WGSL_H
#define PARALLIX_BACKEND_WEBGPU_WGSL_H

#include "../../core/dispatch.h"

namespace XOS::Parallix::WebGpu {

/**
 * @brief Generate WGSL source with a guarded one-dimensional entry point.
 * @param kernel Frozen program, borrowed for this call.
 * @return Owned source with entry compute_main.
 * @throws std::invalid_argument If the target cannot lower this graph.
 */
[[nodiscard]] std::string Generate(const Kernel& kernel);

}  // namespace XOS::Parallix::WebGpu

#endif
