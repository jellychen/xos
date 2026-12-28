/**
 * @file hlsl.h
 * @brief Generate HLSL source with a guarded one-dimensional entry point.
 */

#ifndef PARALLIX_BACKEND_DIRECTX_12_HLSL_H
#define PARALLIX_BACKEND_DIRECTX_12_HLSL_H

#include "../../core/dispatch.h"

namespace XOS::Parallix::DirectX12 {

/**
 * @brief Generate HLSL source with a guarded one-dimensional entry point.
 * @param kernel Frozen program, borrowed for this call.
 * @return Owned source with entry compute_main.
 * @throws std::invalid_argument If the target cannot lower this graph.
 */
[[nodiscard]] std::string Generate(const Kernel& kernel);

}  // namespace XOS::Parallix::DirectX12

#endif
