/**
 * @file execute.h
 * @brief Apple Core ML dense inference requiring Neural Engine placement in the compute plan.
 */

#ifndef PARALLIX_BACKEND_CORE_ML_EXECUTE_H
#define PARALLIX_BACKEND_CORE_ML_EXECUTE_H

#include "../../core/dispatch.h"
#include "../../core/driver.h"

namespace XOS::Parallix::CoreMl {

/**
 * @brief Initialize the selected Core ML adapter for repeated submissions.
 * @param ordinal Zero-based adapter index.
 * @return Executor retaining the device for its lifetime.
 * @throws std::invalid_argument For an unavailable adapter.
 * @throws std::runtime_error For driver initialization failure.
 */
[[nodiscard]] Detail::Submit Create(std::uint32_t ordinal);

/**
 * @brief List available Core ML adapters.
 * @return Owned labels in launch ordinal order.
 * @throws std::runtime_error On driver failure.
 */
[[nodiscard]] std::vector<std::string> DeviceNames();

}  // namespace XOS::Parallix::CoreMl

#endif
