/**
 * @file compile.cc
 * @brief Build device-specific AMD code objects with HIPRTC.
 */

#include "compile.h"

#include "source.h"

#include <memory>
#include <stdexcept>

#include <hip/hiprtc.h>

namespace XOS::Parallix::Hip {
namespace {

/**
 * @brief Preserve HIPRTC error strings for failed compiler operations.
 * @param status Result from the compiler library.
 * @throws std::runtime_error When the operation failed.
 */
void Check(hiprtcResult status) {
    if (status != HIPRTC_SUCCESS) {
        throw std::runtime_error(hiprtcGetErrorString(status));
    }
}

}

/**
 * @brief Compile the recorded graph for the selected adapter with contraction disabled.
 * @param kernel Frozen graph to lower.
 * @param architecture Nonempty AMD GPU target identifier.
 * @return Owned binary module including any embedded zero bytes.
 * @throws std::invalid_argument For an empty target or unsupported program.
 * @throws std::runtime_error On compiler or diagnostic failure.
 */
std::vector<char> Compile(const Kernel& kernel, std::string_view architecture) {
    if (architecture.empty() || architecture.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("Invalid HIP architecture");
    }
    const auto    source    = Generate(kernel);
    const auto    target    = "--gpu-architecture=" + std::string(architecture);
    const char*   options[] = {target.c_str(), "-std=c++17", "-ffp-contract=off", "-fno-fast-math"};
    hiprtcProgram program   = nullptr;
    Check(hiprtcCreateProgram(&program, source.c_str(), "parallix.hip", 0, nullptr, nullptr));
    const auto release = [](hiprtcProgram* handle) { hiprtcDestroyProgram(handle); };
    const std::unique_ptr<hiprtcProgram, decltype(release)> guard(&program, release);

    /*
     * Retrieve the log before destroying the program so a failing graph
     * reports its source location, even during offline compilation.
     */
    const auto status =
        hiprtcCompileProgram(program, static_cast<int>(std::size(options)), options);
    std::size_t size = 0;
    if (status != HIPRTC_SUCCESS) {
        Check(hiprtcGetProgramLogSize(program, &size));
        std::string log(size, '\0');
        if (size) {
            Check(hiprtcGetProgramLog(program, log.data()));
        }
        throw std::runtime_error(std::string(hiprtcGetErrorString(status)) + " " + log);
    }
    Check(hiprtcGetCodeSize(program, &size));
    if (!size) {
        throw std::runtime_error("HIPRTC produced an empty code object");
    }
    std::vector<char> binary(size);
    Check(hiprtcGetCode(program, binary.data()));
    return binary;
}

}  // namespace XOS::Parallix::Hip
