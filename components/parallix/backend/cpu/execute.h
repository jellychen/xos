/**
 * @file execute.h
 * @brief Interpret an element kernel on disjoint CPU ranges without a JIT.
 */

#ifndef PARALLIX_BACKEND_CPU_EXECUTE_H
#define PARALLIX_BACKEND_CPU_EXECUTE_H

#include "../../core/dispatch.h"
#include "../../core/driver.h"

namespace XOS::Parallix::Cpu {

/**
 * @brief Initialize the selected Cpu adapter for repeated submissions.
 * @param ordinal Zero-based adapter index.
 * @return Executor retaining the device for its lifetime.
 * @throws std::invalid_argument For an unavailable adapter.
 * @throws std::runtime_error For driver initialization failure.
 */
[[nodiscard]] Detail::Submit Create(std::uint32_t ordinal);

/**
 * @brief Interpret an element kernel on disjoint CPU ranges without a JIT.
 * @param kernel Immutable program.
 * @param dispatch Borrowed bindings, retained until synchronous completion.
 * @throws std::invalid_argument For invalid arguments or unlowered operations.
 * @throws std::system_error If a worker cannot be started.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch);

/**
 * @brief Describe the host interpreter.
 * @return One process-local CPU target.
 */
[[nodiscard]] std::vector<std::string> DeviceNames();

}  // namespace XOS::Parallix::Cpu

#endif
