/**
 * @file execute.h
 * @brief Compile HIP C++, dispatch on the selected HIP device and copy writable arrays back.
 */

#ifndef PARALLIX_BACKEND_HIP_EXECUTE_H
#define PARALLIX_BACKEND_HIP_EXECUTE_H

#include "../../core/dispatch.h"
#include "../../core/driver.h"

namespace XOS::Parallix::Hip {

/**
 * @brief Initialize the selected HIP adapter for repeated submissions.
 * @param ordinal Zero-based adapter index.
 * @return Executor retaining the device for its lifetime.
 * @throws std::invalid_argument For an unavailable adapter.
 * @throws std::runtime_error For driver initialization failure.
 */
[[nodiscard]] Detail::Submit Create(std::uint32_t ordinal);

/**
 * @brief Open one device with native persistent array storage.
 * @param ordinal Adapter index.
 * @param resident Array context initialized for this computer.
 * @return Executor sharing the device used for resident transfers.
 * @throws std::invalid_argument For an invalid adapter index.
 * @throws std::runtime_error On initialization failure.
 */
[[nodiscard]] Detail::Submit Open(std::uint32_t ordinal, Detail::ResidentContext& resident);

/**
 * @brief List available HIP adapters.
 * @return Owned labels in launch ordinal order.
 * @throws std::runtime_error On driver failure.
 */
[[nodiscard]] std::vector<std::string> DeviceNames();

/**
 * @brief Compile HIP C++, dispatch on the selected HIP device and copy writable arrays back.
 * @param kernel Immutable program.
 * @param dispatch Borrowed bindings, retained until synchronous completion.
 * @param ordinal Zero-based HIP device index.
 * @throws std::invalid_argument For incompatible arguments.
 * @throws std::runtime_error On HIP resource, compilation or execution failure.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal);

}  // namespace XOS::Parallix::Hip

#endif
