/**
 * @file dawn-device.cc
 * @brief Manage the native WebGPU graphics device independently of compute work.
 */

#include "dawn-device.h"

#include <memory>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Acquire the hardware queue once, retrying after construction failures.
 * @return Native graphics context.
 * @throws std::runtime_error If no native GPU is available.
 */
const DawnContext& RasterDawnDevice() {
    static const DawnContext device;
    return device;
}

/**
 * @brief Wait on the queue marker for all submissions preceding this call.
 * @throws std::runtime_error If Dawn cannot signal successful completion.
 */
void WaitForDawnDraws() {
    /*
     * WaitAnyOnly delivers completion on this thread. Retain the status independently
     * of the stack in case a failed wait leaves the future pending.
     */
    const auto  completed = std::make_shared<bool>(false);
    const auto& gpu       = RasterDawnDevice();
    gpu.Wait(gpu.queue_.OnSubmittedWorkDone(
        wgpu::CallbackMode::WaitAnyOnly,
        [completed](wgpu::QueueWorkDoneStatus status, wgpu::StringView) {
            *completed = status == wgpu::QueueWorkDoneStatus::Success;
        }));
    if (!*completed) {
        throw std::runtime_error("Dawn queue completion failed");
    }
}

}  // namespace XOS::Nerion::Detail
