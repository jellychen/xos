/**
 * @file execute.h
 * @brief Execute SPIR-V on a selected Vulkan compute queue with synchronous readback.
 */

#ifndef PARALLIX_BACKEND_VULKAN_EXECUTE_H
#define PARALLIX_BACKEND_VULKAN_EXECUTE_H

#include "../../core/dispatch.h"
#include "../../core/driver.h"

namespace XOS::Parallix::Vulkan {

/**
 * @brief Initialize the selected Vulkan adapter for repeated submissions.
 * @param ordinal Zero-based adapter index.
 * @return Executor retaining the device for its lifetime.
 * @throws std::invalid_argument For an unavailable adapter.
 * @throws std::runtime_error For driver initialization failure.
 */
[[nodiscard]] Detail::Submit Create(std::uint32_t ordinal);

/**
 * @brief Open one device and install its persistent array allocator.
 * @param ordinal Adapter index.
 * @param context Array context initialized for this computer.
 * @return Executor using the same native device for all buffers.
 * @throws std::invalid_argument For an invalid adapter index.
 * @throws std::runtime_error On initialization failure.
 */
[[nodiscard]] Detail::Submit Open(std::uint32_t ordinal, Detail::ResidentContext& context);

/**
 * @brief Execute SPIR-V on a selected Vulkan compute queue with synchronous readback.
 * @param kernel Immutable program.
 * @param dispatch Borrowed bindings, retained until synchronous completion.
 * @param ordinal Zero-based Vulkan adapter index.
 * @throws std::invalid_argument For invalid arguments.
 * @throws std::length_error For device limit violations.
 * @throws std::runtime_error On device or submission failure.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal);

/**
 * @brief List Vulkan compute adapters.
 * @return Device labels ordered by launch ordinal.
 * @throws std::runtime_error On driver failure.
 */
[[nodiscard]] std::vector<std::string> DeviceNames();

}  // namespace XOS::Parallix::Vulkan

#endif
