/**
 * @file spirv.h
 * @brief Emit SPIR-V 1.3 words directly for a Vulkan 1.1 compute pipeline.
 */

#ifndef PARALLIX_BACKEND_VULKAN_SPIRV_H
#define PARALLIX_BACKEND_VULKAN_SPIRV_H

#include "../../core/dispatch.h"

namespace XOS::Parallix::Vulkan {

/**
 * @brief Emit SPIR-V 1.3 words directly for a Vulkan 1.1 compute pipeline.
 * @param kernel Frozen program, borrowed for this call.
 * @return Owned module with entry main and storage descriptors in set zero.
 * @throws std::invalid_argument If the target cannot lower this graph.
 */
[[nodiscard]] std::vector<std::uint32_t> Generate(const Kernel& kernel);

}  // namespace XOS::Parallix::Vulkan

#endif
