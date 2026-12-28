/**
 * @file nvrtc.cc
 * @brief Compile CUDA C++ to PTX with NVRTC for a virtual architecture.
 */

#include "nvrtc.h"

#include "source.h"

#include <memory>
#include <stdexcept>

#include <nvrtc.h>

namespace XOS::Parallix::Cuda {

namespace {
/**
 * @brief Propagate compiler API failures.
 * @param status Result of a single NVRTC operation.
 * @throws std::runtime_error On failure.
 */
void Check(nvrtcResult status) {
    if (status != NVRTC_SUCCESS) {
        throw std::runtime_error(nvrtcGetErrorString(status));
    }
}

}

/**
 * @brief Compile CUDA C++ to PTX with NVRTC for a virtual architecture.
 * @param kernel Frozen scalar program.
 * @param architecture Compute capability as major times ten plus minor.
 * @return Owned PTX text ready for the CUDA driver.
 * @throws std::invalid_argument For an unsupported graph.
 * @throws std::runtime_error For compiler or target errors.
 */
std::string CompilePtx(const Kernel& kernel, int architecture) {
    const auto   source    = Generate(kernel);
    const auto   arch      = "--gpu-architecture=compute_" + std::to_string(architecture);
    const char*  options[] = {arch.c_str(), "--std=c++17", "--fmad=false"};
    nvrtcProgram program   = nullptr;
    Check(nvrtcCreateProgram(&program, source.c_str(), "parallix.cu", 0, nullptr, nullptr));

    /*
     * Keep the program alive through diagnostic and PTX retrieval. NVRTC
     * includes a terminating null in both reported byte counts.
     */
    const auto release = [](nvrtcProgram* handle) { nvrtcDestroyProgram(handle); };
    const std::unique_ptr<nvrtcProgram, decltype(release)> guard(&program, release);
    const auto  status = nvrtcCompileProgram(program, 3, options);
    std::size_t length = 0;
    if (status != NVRTC_SUCCESS) {
        Check(nvrtcGetProgramLogSize(program, &length));
        std::string log(length, '\0');
        if (length) {
            Check(nvrtcGetProgramLog(program, log.data()));
        }
        throw std::runtime_error(std::string(nvrtcGetErrorString(status)) + ": " + log);
    }
    Check(nvrtcGetPTXSize(program, &length));
    if (!length) {
        throw std::runtime_error("NVRTC produced no PTX");
    }
    std::string ptx(length, '\0');
    Check(nvrtcGetPTX(program, ptx.data()));
    ptx.pop_back();
    return ptx;
}

}  // namespace XOS::Parallix::Cuda
