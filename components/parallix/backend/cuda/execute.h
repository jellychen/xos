/**
 * @file execute.h
 * @brief JIT and execute a one-dimensional CUDA kernel on the requested device.
 */

#ifndef PARALLIX_BACKEND_CUDA_EXECUTE_H
#define PARALLIX_BACKEND_CUDA_EXECUTE_H

#include "../../core/dispatch.h"
#include "../../core/driver.h"

namespace XOS::Parallix::Cuda {

/**
 * @brief Initialize the selected Cuda adapter for repeated submissions.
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
 * @brief List available CUDA adapters.
 * @return Owned labels in launch ordinal order.
 * @throws std::runtime_error On driver failure.
 */
[[nodiscard]] std::vector<std::string> DeviceNames();

/**
 * @brief JIT and execute a one-dimensional CUDA kernel on the requested device.
 * @param kernel Immutable program.
 * @param dispatch Borrowed bindings, retained until synchronous completion.
 * @param ordinal CUDA device number, starting at zero.
 * @throws std::invalid_argument For incompatible bindings.
 * @throws std::runtime_error For driver or compiler errors.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal);

}  // namespace XOS::Parallix::Cuda

#endif
