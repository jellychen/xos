/**
 * @file execute.h
 * @brief Execute HLSL on a selected DirectX 12 compute queue with synchronous readback.
 */

#ifndef PARALLIX_BACKEND_DIRECTX_12_EXECUTE_H
#define PARALLIX_BACKEND_DIRECTX_12_EXECUTE_H

#include "../../core/dispatch.h"
#include "../../core/driver.h"

namespace XOS::Parallix::DirectX12 {

/**
 * @brief Compile a compute shader without opening a GPU.
 * @param kernel Frozen program for the Windows shader compiler.
 * @return Owned DXBC bytecode.
 * @throws std::invalid_argument For unsupported graph operations.
 * @throws std::runtime_error For compilation failure.
 */
[[nodiscard]] std::vector<std::uint8_t> CompileDxbc(const Kernel& kernel);

/**
 * @brief Initialize the selected DirectX 12 adapter for repeated submissions.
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
 * @brief Execute HLSL on a selected DirectX 12 compute queue with synchronous readback.
 * @param kernel Immutable program.
 * @param dispatch Borrowed bindings, retained until synchronous completion.
 * @param ordinal Zero-based DirectX 12 adapter index.
 * @throws std::invalid_argument For invalid arguments.
 * @throws std::length_error For device limit violations.
 * @throws std::runtime_error On device or submission failure.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal);

/**
 * @brief List DirectX 12 compute adapters.
 * @return Device labels ordered by launch ordinal.
 * @throws std::runtime_error On driver failure.
 */
[[nodiscard]] std::vector<std::string> DeviceNames();

}  // namespace XOS::Parallix::DirectX12

#endif
