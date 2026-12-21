/**
 * @file cuda-nvrtc.h
 * @brief Optional CUDA runtime compiler dispatch.
 */

#ifndef NXR_RENDER_TRACER_BACKEND_CUDA_NVRTC_H
#define NXR_RENDER_TRACER_BACKEND_CUDA_NVRTC_H

#include <nvrtc.h>

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve the NVIDIA runtime compiler on the first CUDA device attempt.
 */
class CudaNvrtcApi final {
public:

    /**
     * @brief Open and verify the optional NVRTC loader.
     * @throws TraceException If the compiler runtime or a required entry point is unavailable.
     */
    CudaNvrtcApi();

    /**
     * @brief Release the compiler library at process teardown.
     */
    ~CudaNvrtcApi();

    CudaNvrtcApi(const CudaNvrtcApi&)            = delete;
    CudaNvrtcApi& operator=(const CudaNvrtcApi&) = delete;

    /**
     * @brief Runtime compilation, architecture discovery, diagnostics and binary output.
     */
    decltype(&::nvrtcGetErrorString)       error_string_{};
    decltype(&::nvrtcGetNumSupportedArchs) architecture_count_{};
    decltype(&::nvrtcGetSupportedArchs)    architectures_{};
    decltype(&::nvrtcCreateProgram)        create_{};
    decltype(&::nvrtcDestroyProgram)       destroy_{};
    decltype(&::nvrtcCompileProgram)       compile_{};
    decltype(&::nvrtcGetProgramLogSize)    log_size_{};
    decltype(&::nvrtcGetProgramLog)        log_{};
    decltype(&::nvrtcGetPTXSize)           ptx_size_{};
    decltype(&::nvrtcGetPTX)               ptx_{};
    decltype(&::nvrtcGetCUBINSize)         cubin_size_{};
    decltype(&::nvrtcGetCUBIN)             cubin_{};

private:

    /**
     * @brief Owned compiler library.
     */
    void* library_{};
};

/**
 * @brief Borrow the shared NVRTC compiler API.
 * @return Compiler dispatch retained until process teardown.
 */
[[nodiscard]] const CudaNvrtcApi& GetCudaNvrtcApi();

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_BACKEND_CUDA_NVRTC_H
