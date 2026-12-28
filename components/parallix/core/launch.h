/**
 * @file launch.h
 * @brief Submit explicit kernel graphs using a chosen device.
 */

#ifndef PARALLIX_CORE_LAUNCH_H
#define PARALLIX_CORE_LAUNCH_H

#include "computer.h"
#include "device.h"
#include "dispatch.h"

#include <initializer_list>

namespace XOS::Parallix {

/**
 * @brief Run synchronously on a specific backend and ordinal.
 * @param kernel Frozen program.
 * @param dispatch Host bindings borrowed for this call.
 * @param device Device from discovery or an explicit backend and ordinal.
 * @throws std::invalid_argument For invalid bindings or target selection.
 * @throws std::runtime_error For compilation or device failure.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, const Device& device);

/**
 * @brief Infer the launch size from equal-length arrays.
 * @param kernel Frozen program.
 * @param buffers Borrowed arrays in declaration order.
 * @param parameters Scalar arguments in declaration order.
 * @param device Requested target. Defaults to CPU.
 * @throws std::invalid_argument For inconsistent inputs or an unavailable target.
 * @throws std::runtime_error For compiler or device failure.
 */
void Run(
    const Kernel&                           kernel,
    std::initializer_list<std::span<float>> buffers,
    std::initializer_list<float>            parameters = {},
    const Device&                           device     = Backend::CPU);

/**
 * @brief Run a contiguous array or span list on a temporary computer.
 * @param kernel Frozen program.
 * @param arrays Mutable float storage or an ordered sequence of spans.
 * @param parameters Scalar arguments in declaration order.
 * @param device Requested target. Defaults to CPU.
 * @throws std::invalid_argument For inconsistent bindings.
 * @throws std::runtime_error On execution failure.
 */
template <
    Detail::ArrayBinding                        Arrays,
    std::convertible_to<std::span<const float>> Scalars = std::initializer_list<float>>
void Run(
    const Kernel& kernel,
    Arrays&&      arrays,
    Scalars&&     parameters = {},
    const Device& device     = Backend::CPU) {
    Computer(device).Run(kernel, std::forward<Arrays>(arrays), std::forward<Scalars>(parameters));
}

}  // namespace XOS::Parallix

#endif
