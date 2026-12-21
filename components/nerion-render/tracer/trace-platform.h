/**
 * @file trace-platform.h
 * @brief Platform and CPU capability discovery shared by tracer entry points.
 */

#ifndef NXR_RENDER_TRACER_TRACE_PLATFORM_H
#define NXR_RENDER_TRACER_TRACE_PLATFORM_H

#include "trace-capabilities.h"

#include <array>
#include <functional>

namespace XOS::Nerion::Detail {

/**
 * @brief Automatic priority from native hardware traversal through GPU and CPU BVH traversal.
 */
inline constexpr std::array kTraceBackends{
    TraceBackend::METAL_RAY_TRACING,
    TraceBackend::VULKAN_RAY_TRACING,
    TraceBackend::D3D12_RAY_TRACING,
    TraceBackend::METAL_COMPUTE,
    TraceBackend::VULKAN_COMPUTE,
    TraceBackend::CUDA,
    TraceBackend::D3D12_COMPUTE,
    TraceBackend::DIRECTX_COMPUTE,
    TraceBackend::WEBGPU_COMPUTE,
    TraceBackend::CPU};

/**
 * @brief Read platform information without opening graphics APIs.
 * @return OS and scheduling information, with graphics adapters left to the caller.
 */
[[nodiscard]] TraceCapabilities ReadTracePlatform();

/**
 * @brief Return the logical CPU capacity available to this process.
 * @return At least one worker, with one used for cooperative builds.
 */
[[nodiscard]] unsigned TraceLogicalProcessors() noexcept;

/**
 * @brief Fill OS information using the selected platform implementation.
 * @param capabilities Destination for OS identity and scheduling requirements.
 */
void ReadTracePlatformIdentity(TraceCapabilities& capabilities);

/**
 * @brief Defer work on the Emscripten event loop in a single-threaded build.
 * @param work Owned operation to run later on the submitting event loop.
 */
void ScheduleTraceEventLoop(std::function<void()>&& work);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_PLATFORM_H
