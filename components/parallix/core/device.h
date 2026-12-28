/**
 * @file device.h
 * @brief Discover execution devices and submit checked synchronous launches.
 */

#ifndef PARALLIX_CORE_DEVICE_H
#define PARALLIX_CORE_DEVICE_H

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Select an execution API. Code generation can also work without a device.
 */
enum class Backend {
    /**
     * @brief Portable host interpreter.
     */
    CPU,

    /**
     * @brief NVIDIA CUDA driver and NVRTC.
     */
    CUDA,

    /**
     * @brief Vulkan compute using the SPIR-V backend.
     */
    VULKAN,

    /**
     * @brief Apple Metal compute.
     */
    METAL,

    /**
     * @brief Native WebGPU using Dawn.
     */
    WEBGPU,

    /**
     * @brief DirectX 12 compute with HLSL compilation on Windows.
     */
    DIRECTX_12,

    /**
     * @brief Native CPU kernel compiled by the asm component.
     */
    CPU_JIT,

    /**
     * @brief Host C++ kernels optimized and compiled at runtime by Clang and LLVM.
     */
    CPP_JIT_LLVM,

    /**
     * @brief OpenCL C 1.2 with an in-order command queue.
     */
    OPENCL,

    /**
     * @brief AMD ROCm with HIPRTC and HIP module execution.
     */
    HIP,

    /**
     * @brief Intel GPU computing with oneAPI Level Zero and ocloc.
     */
    LEVEL_ZERO,

    /**
     * @brief Apple Core ML dense inference requiring Neural Engine placement in the compute plan.
     */
    CORE_ML,

    /**
     * @brief Apple tensor graphs bound to a Metal command queue.
     */
    MPS_GRAPH,

    /**
     * @brief Apple Accelerate CPU neural network kernels.
     */
    BNNS,

    /**
     * @brief Dense inference on an explicit OpenVINO NPU, GPU or CPU plugin.
     */
    OPENVINO,
};

/**
 * @brief Select a backend-local ordinal. Discovery also fills the display name.
 * Ordinals are process-local and should not be persisted across restarts.
 */
struct Device {
    /**
     * @brief Allow a backend alone to select its first device.
     * @param backend Required execution API.
     * @param index Zero-based ordinal within this backend.
     */
    Device(Backend backend, std::uint32_t index = 0) noexcept : backend_(backend), index_(index) {
    }

    /**
     * @brief Target API; no implicit fallback.
     */
    Backend backend_;

    /**
     * @brief Ordinal within the backend device list.
     */
    std::uint32_t index_;

    /**
     * @brief Display name from discovery, empty for a manual selection.
     */
    std::string name_;
};

/**
 * @brief Distinguish dedicated tensor engines from general-purpose kernel executors.
 * @param backend Selected runtime.
 * @return True for backends limited to specialized tensor graphs.
 */
[[nodiscard]] bool IsTensorBackend(Backend backend) noexcept;

/**
 * @brief Describe an API for logging and device selection.
 * @param backend API identifier.
 * @return Static backend name.
 */
[[nodiscard]] std::string_view Name(Backend backend) noexcept;

/**
 * @brief Enumerate visible adapters for one compiled execution API.
 * @param backend API to probe.
 * @return Owned list, empty for a generator-only or unavailable API.
 */
[[nodiscard]] std::vector<Device> Devices(Backend backend);

/**
 * @brief Enumerate all available backend and adapter pairs.
 * @return Owned device choices, including CPU. The same GPU may appear under several APIs.
 */
[[nodiscard]] std::vector<Device> Devices();

/**
 * @brief List execution APIs with at least one visible device.
 * @return One entry per available API, excluding code generators without execution.
 */
[[nodiscard]] std::vector<Backend> Backends();

}  // namespace XOS::Parallix

#endif
