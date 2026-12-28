/**
 * @file execute.h
 * @brief Apple Accelerate CPU neural network kernels.
 */

#ifndef PARALLIX_BACKEND_BNNS_EXECUTE_H
#define PARALLIX_BACKEND_BNNS_EXECUTE_H

#include "../../core/dispatch.h"
#include "../../core/driver.h"

namespace XOS::Parallix::Bnns {

/**
 * @brief Initialize the selected BNNS adapter for repeated submissions.
 * @param ordinal Zero-based adapter index.
 * @return Executor retaining the device for its lifetime.
 * @throws std::invalid_argument For an unavailable adapter.
 * @throws std::runtime_error For driver initialization failure.
 */
[[nodiscard]] Detail::Submit Create(std::uint32_t ordinal);

/**
 * @brief List available BNNS adapters.
 * @return Owned labels in launch ordinal order.
 * @throws std::runtime_error On driver failure.
 */
[[nodiscard]] std::vector<std::string> DeviceNames();

}  // namespace XOS::Parallix::Bnns

#endif
