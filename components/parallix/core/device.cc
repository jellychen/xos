/**
 * @file device.cc
 * @brief Route execution to explicit backend-local adapters.
 */

#include "device.h"

#include "../backend/cpu/execute.h"
#if defined(PARALLIX_HAS_CPP_JIT_LLVM)
#include "../backend/cpu-jit-llvm/execute.h"
#endif
#if defined(PARALLIX_HAS_CPU_JIT)
#include "../backend/cpu-jit/execute.h"
#endif
#include "driver.h"

#if defined(PARALLIX_HAS_DIRECTX_12)
#include "../backend/directx-12/execute.h"
#endif
#if defined(PARALLIX_HAS_CUDA)
#include "../backend/cuda/execute.h"
#endif
#if defined(PARALLIX_HAS_METAL)
#include "../backend/metal/execute.h"
#endif
#if defined(PARALLIX_HAS_WEBGPU)
#include "../backend/webgpu/execute.h"
#endif
#if defined(PARALLIX_HAS_VULKAN)
#include "../backend/vulkan/execute.h"
#endif
#if defined(PARALLIX_HAS_OPENCL)
#include "../backend/opencl/execute.h"
#endif
#if defined(PARALLIX_HAS_HIP)
#include "../backend/hip/execute.h"
#endif
#if defined(PARALLIX_HAS_LEVEL_ZERO)
#include "../backend/level-zero/execute.h"
#endif
#if defined(PARALLIX_HAS_CORE_ML)
#include "../backend/core-ml/execute.h"
#endif
#if defined(PARALLIX_HAS_MPS_GRAPH)
#include "../backend/mps-graph/execute.h"
#endif
#if defined(PARALLIX_HAS_BNNS)
#include "../backend/bnns/execute.h"
#endif
#if defined(PARALLIX_HAS_OPENVINO)
#include "../backend/openvino/execute.h"
#endif

#include <stdexcept>
#include <utility>

namespace XOS::Parallix {
namespace Detail {

/**
 * @brief Look up a compiled execution backend without initializing other APIs.
 * @param backend Requested API.
 * @return Static factory pair.
 * @throws std::invalid_argument For unavailable or source-only backends.
 */
const Driver& FindDriver(Backend backend) {
    switch (backend) {
    case Backend::CPU: {
        /*
         * Keep both callbacks bound to the same implementation.
         */
        static constexpr Driver kDriver{Cpu::DeviceNames, Cpu::Create};
        return kDriver;
    }
#if defined(PARALLIX_HAS_CPP_JIT_LLVM)
    case Backend::CPP_JIT_LLVM: {
        static constexpr Driver kDriver{CppJitLlvm::DeviceNames, CppJitLlvm::Create};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_CPU_JIT)
    case Backend::CPU_JIT: {
        static constexpr Driver kDriver{CpuJit::DeviceNames, CpuJit::Create};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_CUDA)
    case Backend::CUDA: {
        /*
         * Keep both callbacks bound to the same implementation.
         */
        static constexpr Driver kDriver{Cuda::DeviceNames, Cuda::Create, Cuda::Open};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_VULKAN)
    case Backend::VULKAN: {
        /*
         * Keep both callbacks bound to the same implementation.
         */
        static constexpr Driver kDriver{Vulkan::DeviceNames, Vulkan::Create, Vulkan::Open};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_METAL)
    case Backend::METAL: {
        /*
         * Keep both callbacks bound to the same implementation.
         */
        static constexpr Driver kDriver{Metal::DeviceNames, Metal::Create, Metal::Open};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_WEBGPU)
    case Backend::WEBGPU: {
        /*
         * Keep both callbacks bound to the same implementation.
         */
        static constexpr Driver kDriver{WebGpu::DeviceNames, WebGpu::Create, WebGpu::Open};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_DIRECTX_12)
    case Backend::DIRECTX_12: {
        /*
         * Use identical DXGI filtering for discovery and queue selection.
         */
        static constexpr Driver kDriver{DirectX12::DeviceNames, DirectX12::Create, DirectX12::Open};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_OPENCL)
    case Backend::OPENCL: {
        static constexpr Driver kDriver{OpenCl::DeviceNames, OpenCl::Create, OpenCl::Open};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_HIP)
    case Backend::HIP: {
        static constexpr Driver kDriver{Hip::DeviceNames, Hip::Create, Hip::Open};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_LEVEL_ZERO)
    case Backend::LEVEL_ZERO: {
        static constexpr Driver kDriver{LevelZero::DeviceNames, LevelZero::Create, LevelZero::Open};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_CORE_ML)
    case Backend::CORE_ML: {
        static constexpr Driver kDriver{CoreMl::DeviceNames, CoreMl::Create};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_MPS_GRAPH)
    case Backend::MPS_GRAPH: {
        static constexpr Driver kDriver{MpsGraph::DeviceNames, MpsGraph::Create};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_BNNS)
    case Backend::BNNS: {
        static constexpr Driver kDriver{Bnns::DeviceNames, Bnns::Create};
        return kDriver;
    }
#endif
#if defined(PARALLIX_HAS_OPENVINO)
    case Backend::OPENVINO: {
        static constexpr Driver kDriver{OpenVino::DeviceNames, OpenVino::Create};
        return kDriver;
    }
#endif
    default: throw std::invalid_argument(std::string(Name(backend)) + " execution is unavailable");
    }
}

}  // namespace Detail

/**
 * @brief Identify adapters accepting only specialized neural network kernels.
 * @param backend Runtime to classify, regardless of local availability.
 * @return True when arbitrary Map and general kernel execution are unavailable.
 */
bool IsTensorBackend(Backend backend) noexcept {
    return backend == Backend::MPS_GRAPH || backend == Backend::CORE_ML ||
           backend == Backend::BNNS || backend == Backend::OPENVINO;
}

/**
 * @brief Describe an API for logging and device selection.
 * @param backend API identifier.
 * @return Static backend name.
 */
std::string_view Name(Backend backend) noexcept {
    switch (backend) {
    case Backend::OPENVINO:     return "OpenVINO";
    case Backend::OPENCL:       return "OpenCL";
    case Backend::HIP:          return "HIP";
    case Backend::LEVEL_ZERO:   return "Level Zero";
    case Backend::CORE_ML:      return "Core ML";
    case Backend::MPS_GRAPH:    return "MPSGraph";
    case Backend::BNNS:         return "BNNS";
    case Backend::CPU:          return "CPU";
    case Backend::CPP_JIT_LLVM: return "cpp-jit-llvm";
    case Backend::CPU_JIT:      return "CPU JIT";
    case Backend::CUDA:         return "CUDA";
    case Backend::METAL:        return "Metal";
    case Backend::VULKAN:       return "Vulkan";
    case Backend::WEBGPU:       return "WebGPU (Dawn)";
    case Backend::DIRECTX_12:   return "DirectX 12";
    }
    return "Unknown";
}

/**
 * @brief Enumerate visible adapters for one compiled execution API.
 * @param backend API to probe.
 * @return Owned list, empty for a generator-only or unavailable API.
 */
std::vector<Device> Devices(Backend backend) {
    /*
     * Probe only the requested driver. An unavailable GPU API must not hide
     * other usable devices on a machine with multiple runtimes.
     */
    std::vector<Device>      result;
    std::vector<std::string> names;
    try {
        names = Detail::FindDriver(backend).names_();
    } catch (const std::invalid_argument&) {
        return {};
    } catch (const std::runtime_error&) {
        return {};
    }
    for (auto& name : names) {
        auto& item = result.emplace_back(backend, static_cast<std::uint32_t>(result.size()));
        item.name_ = std::move(name);
    }
    return result;
}

/**
 * @brief Enumerate all available backend and adapter pairs.
 * @return Owned device choices, including CPU. The same GPU may appear under several APIs.
 */
std::vector<Device> Devices() {
    std::vector<Device> result;
    for (auto backend :
         {Backend::CPU,
          Backend::CPU_JIT,
          Backend::CPP_JIT_LLVM,
          Backend::CUDA,
          Backend::VULKAN,
          Backend::METAL,
          Backend::WEBGPU,
          Backend::OPENCL,
          Backend::HIP,
          Backend::LEVEL_ZERO,
          Backend::CORE_ML,
          Backend::MPS_GRAPH,
          Backend::BNNS,
          Backend::OPENVINO,
          Backend::DIRECTX_12}) {
        for (auto& device : Devices(backend)) {
            result.push_back(std::move(device));
        }
    }
    return result;
}

/**
 * @brief List execution APIs with at least one visible device.
 * @return One entry per available API, excluding code generators without execution.
 */
std::vector<Backend> Backends() {
    std::vector<Backend> result;
    for (const auto& device : Devices()) {
        if (device.index_ == 0) {
            result.push_back(device.backend_);
        }
    }
    return result;
}

}  // namespace XOS::Parallix
