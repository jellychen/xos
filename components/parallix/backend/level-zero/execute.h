/**
 * @file execute.h
 * @brief Intel GPU computing with oneAPI Level Zero and ocloc.
 */

#ifndef PARALLIX_BACKEND_LEVEL_ZERO_EXECUTE_H
#define PARALLIX_BACKEND_LEVEL_ZERO_EXECUTE_H

#include "../../core/dispatch.h"
#include "../../core/driver.h"

namespace XOS::Parallix::LevelZero {

/**
 * @brief Initialize the selected Level Zero adapter for repeated submissions.
 * @param ordinal Zero-based adapter index.
 * @return Executor retaining the device for its lifetime.
 * @throws std::invalid_argument For an unavailable adapter.
 * @throws std::runtime_error For driver initialization failure.
 */
[[nodiscard]] Detail::Submit Create(std::uint32_t ordinal);

/**
 * @brief Open a shared Level Zero queue and native device array allocator.
 * @param ordinal Zero-based device index.
 * @param resident Array context initialized for the selected device.
 * @return Executor sharing the native context used for explicit transfers.
 * @throws std::invalid_argument For an unknown adapter.
 * @throws std::runtime_error On driver initialization failure.
 */
[[nodiscard]] Detail::Submit Open(std::uint32_t ordinal, Detail::ResidentContext& resident);

/**
 * @brief List available Level Zero adapters.
 * @return Owned labels in launch ordinal order.
 * @throws std::runtime_error On driver failure.
 */
[[nodiscard]] std::vector<std::string> DeviceNames();

/**
 * @brief Intel GPU computing with oneAPI Level Zero and ocloc.
 * @param kernel Immutable program.
 * @param dispatch Borrowed bindings, retained until synchronous completion.
 * @param ordinal Zero-based Level Zero device index.
 * @throws std::invalid_argument For incompatible arguments.
 * @throws std::runtime_error On Level Zero resource, compilation or execution failure.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal);

}  // namespace XOS::Parallix::LevelZero

#endif
