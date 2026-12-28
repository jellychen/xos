/**
 * @file execute.h
 * @brief Apple tensor graphs bound to a Metal command queue.
 */

#ifndef PARALLIX_BACKEND_MPS_GRAPH_EXECUTE_H
#define PARALLIX_BACKEND_MPS_GRAPH_EXECUTE_H

#include "../../core/dispatch.h"
#include "../../core/driver.h"

namespace XOS::Parallix::MpsGraph {

/**
 * @brief Initialize the selected MPSGraph adapter for repeated submissions.
 * @param ordinal Zero-based adapter index.
 * @return Executor retaining the device for its lifetime.
 * @throws std::invalid_argument For an unavailable adapter.
 * @throws std::runtime_error For driver initialization failure.
 */
[[nodiscard]] Detail::Submit Create(std::uint32_t ordinal);

/**
 * @brief List available MPSGraph adapters.
 * @return Owned labels in launch ordinal order.
 * @throws std::runtime_error On driver failure.
 */
[[nodiscard]] std::vector<std::string> DeviceNames();

}  // namespace XOS::Parallix::MpsGraph

#endif
