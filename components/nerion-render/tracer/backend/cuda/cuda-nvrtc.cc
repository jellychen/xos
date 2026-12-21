/**
 * @file cuda-nvrtc.cc
 * @brief Load the NVIDIA compiler independently from application startup.
 */

#include "cuda-nvrtc.h"
#include "../../trace-exception.h"

#include <cuda.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <algorithm>
#include <string>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Open the toolkit's ABI-compatible NVRTC runtime.
 * @return Owned library handle, or null when the runtime is missing.
 */
void* OpenCudaNvrtc() {
    constexpr int kMajor = CUDA_VERSION / 1000;
    constexpr int kMinor = (CUDA_VERSION % 1000) / 10;
#if defined(_WIN32)
    constexpr int kDllMinor = kMajor == 11 ? std::min(kMinor, 2) : kMajor < 11 ? kMinor : 0;
    const auto    name      = L"nvrtc64_" + std::to_wstring(kMajor * 10 + kDllMinor) + L"_0.dll";
    if (const auto module =
            LoadLibraryExW(name.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)) {
        return reinterpret_cast<void*>(module);
    }
    const auto count = GetEnvironmentVariableW(L"CUDA_PATH", nullptr, 0);
    if (count == 0) {
        return nullptr;
    }
    std::wstring root(count, L'\0');
    const auto   length = GetEnvironmentVariableW(L"CUDA_PATH", root.data(), count);
    if (length == 0 || length >= count) {
        return nullptr;
    }
    root.resize(length);
    root += L"\\bin\\";
    root += name;
    return reinterpret_cast<void*>(LoadLibraryExW(
        root.c_str(),
        nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS));
#else
    auto name = "libnvrtc.so." + std::to_string(kMajor);
    if constexpr (kMajor <= 11) {
        name += "." + std::to_string(kMajor == 11 ? std::min(kMinor, 2) : kMinor);
    }
    if (auto* library = dlopen(name.c_str(), RTLD_NOW | RTLD_LOCAL)) {
        return library;
    }
    return dlopen("libnvrtc.so", RTLD_NOW | RTLD_LOCAL);
#endif
}

/**
 * @brief Unload the compiler library.
 * @param library Valid owned platform library handle.
 */
void CloseCudaNvrtc(void* library) noexcept {
#if defined(_WIN32)
    FreeLibrary(reinterpret_cast<HMODULE>(library));
#else
    dlclose(library);
#endif
}

/**
 * @brief Look up a dynamically loaded compiler symbol.
 * @tparam Function Exact NVRTC header signature for the symbol.
 * @param library Handle from OpenCudaNvrtc().
 * @param symbol Exported function name.
 * @param required Whether a missing symbol makes the compiler unusable.
 * @return Callable symbol, or null for an absent optional symbol.
 */
template <class Function>
Function ResolveCudaNvrtc(void* library, const char* symbol, bool required = true) {
#if defined(_WIN32)
    const auto address = GetProcAddress(reinterpret_cast<HMODULE>(library), symbol);
#else
    const auto address = dlsym(library, symbol);
#endif
    if (!address && required) {
        throw TraceException{
            TraceError::BACKEND_UNAVAILABLE, std::string{"NVRTC runtime is missing "} + symbol};
    }
    return reinterpret_cast<Function>(address);
}

}  // namespace

/**
 * @brief Open the compiler only when a CUDA backend needs it.
 */
CudaNvrtcApi::CudaNvrtcApi() : library_(OpenCudaNvrtc()) {
    if (!library_) {
        throw TraceException{TraceError::BACKEND_UNAVAILABLE, "CUDA NVRTC runtime is unavailable"};
    }
    try {
#define NXR_RENDER_LOAD_NVRTC(member, symbol) \
    member = ResolveCudaNvrtc<decltype(member)>(library_, #symbol)
        NXR_RENDER_LOAD_NVRTC(error_string_, nvrtcGetErrorString);
        NXR_RENDER_LOAD_NVRTC(architecture_count_, nvrtcGetNumSupportedArchs);
        NXR_RENDER_LOAD_NVRTC(architectures_, nvrtcGetSupportedArchs);
        NXR_RENDER_LOAD_NVRTC(create_, nvrtcCreateProgram);
        NXR_RENDER_LOAD_NVRTC(destroy_, nvrtcDestroyProgram);
        NXR_RENDER_LOAD_NVRTC(compile_, nvrtcCompileProgram);
        NXR_RENDER_LOAD_NVRTC(log_size_, nvrtcGetProgramLogSize);
        NXR_RENDER_LOAD_NVRTC(log_, nvrtcGetProgramLog);
        NXR_RENDER_LOAD_NVRTC(ptx_size_, nvrtcGetPTXSize);
        NXR_RENDER_LOAD_NVRTC(ptx_, nvrtcGetPTX);
#undef NXR_RENDER_LOAD_NVRTC
        cubin_size_ = ResolveCudaNvrtc<decltype(cubin_size_)>(library_, "nvrtcGetCUBINSize", false);
        cubin_      = ResolveCudaNvrtc<decltype(cubin_)>(library_, "nvrtcGetCUBIN", false);
    } catch (...) {
        CloseCudaNvrtc(library_);
        throw;
    }
}

/**
 * @brief Release the dynamic library.
 */
CudaNvrtcApi::~CudaNvrtcApi() {
    CloseCudaNvrtc(library_);
}

/**
 * @brief Share immutable compiler symbol resolution across render jobs.
 * @return Loaded NVRTC API.
 */
const CudaNvrtcApi& GetCudaNvrtcApi() {
    static const CudaNvrtcApi api;
    return api;
}

}  // namespace XOS::Nerion::Detail
