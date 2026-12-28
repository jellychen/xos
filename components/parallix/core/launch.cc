/**
 * @file launch.cc
 * @brief Submit only to the explicitly selected execution API.
 */

#include "launch.h"

#include "computer.h"

namespace XOS::Parallix {

/**
 * @brief Run synchronously on a specific backend and ordinal.
 * @param kernel Frozen program.
 * @param dispatch Host bindings borrowed for this call.
 * @param device Device from discovery or an explicit backend and ordinal.
 * @throws std::invalid_argument For invalid bindings or target selection.
 * @throws std::runtime_error For compilation or device failure.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, const Device& device) {
    return Computer(device).Run(kernel, dispatch);
}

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
    std::initializer_list<float>            parameters,
    const Device&                           device) {
    return Computer(device).Run(kernel, buffers, parameters);
}

}  // namespace XOS::Parallix
