/**
 * @file trace-platform.cc
 * @brief Report the running platform and its native or event-loop scheduling mode.
 */

#include "trace-platform.h"

#include "trace-cancellation.h"

#include <algorithm>

#if !NXR_RENDER_TRACER_COOPERATIVE
#include <thread>
#endif
namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Describe the architecture of the current executable.
 * @return Portable architecture name.
 */
const char* TraceArchitecture() noexcept {
#if defined(__aarch64__) || defined(_M_ARM64)
    return "arm64";
#elif defined(__arm__) || defined(_M_ARM)
    return "arm";
#elif defined(__x86_64__) || defined(_M_X64)
    return "x86_64";
#elif defined(__i386__) || defined(_M_IX86)
    return "x86";
#elif defined(__wasm64__)
    return "wasm64";
#elif defined(__wasm32__)
    return "wasm32";
#elif defined(__riscv) && __riscv_xlen == 64
    return "riscv64";
#elif defined(__riscv)
    return "riscv32";
#elif defined(__powerpc64__) || defined(__ppc64__) || defined(_ARCH_PPC64)
    return "ppc64";
#elif defined(__powerpc__) || defined(__ppc__) || defined(_ARCH_PPC)
    return "ppc";
#elif defined(__sparc__) || defined(__sparc)
    return sizeof(void*) == 8 ? "sparc64" : "sparc";
#else
    return "unknown";
#endif
}

}  // namespace

/**
 * @brief Return the worker count the current runtime can use.
 * @return At least one CPU worker.
 */
unsigned TraceLogicalProcessors() noexcept {
#if NXR_RENDER_TRACER_COOPERATIVE
    return 1;
#else
    return std::max(std::thread::hardware_concurrency(), 1u);
#endif
}

/**
 * @brief Collect portable OS, CPU and event-loop capabilities.
 * @return Host information without adapter probes.
 */
TraceCapabilities ReadTracePlatform() {
    TraceCapabilities caps;
    ReadTracePlatformIdentity(caps);
    caps.architecture_       = TraceArchitecture();
    caps.logical_processors_ = TraceLogicalProcessors();
    caps.worker_threads_     = !NXR_RENDER_TRACER_COOPERATIVE;
#if defined(NXR_RENDER_TRACER_HAS_OIDN)
    caps.denoise_compiled_ = true;
#endif
    return caps;
}

}  // namespace XOS::Nerion::Detail
