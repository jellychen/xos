/**
 * @file trace-device.h
 * @brief Batch interface for native and software triangle queries.
 */

#ifndef NXR_RENDER_TRACER_TRACE_DEVICE_H
#define NXR_RENDER_TRACER_TRACE_DEVICE_H

#include "trace-device-info.h"
#include "trace-bvh.h"
#include "trace-options.h"
#include "../core/color.h"
#include "../core/pixel-size.h"

#include <functional>
#include <memory>
#include <optional>

namespace XOS::Nerion::Detail {

struct TraceDeviceScene;
struct TraceSceneUpdate;
class TraceGpuWork;

/**
 * @brief Process a batch of rays and overwrite one hit per ray.
 */
using TraceQueries = std::function<void(std::span<const TraceRay>, std::span<TraceHit>)>;

/**
 * @brief Add device-integrated samples to the premultiplied frame sums for a cropped tile.
 * @details Commit the slice only after all its samples have been integrated and read back.
 *          Leave the frame sums untouched on failure so the scheduler can retry the slice.
 */
using TraceTileDispatch = std::function<void(
    std::size_t,
    PixelSize,
    unsigned,
    unsigned,
    std::span<Color>,
    TraceGpuWork&,
    TraceStopToken)>;

/**
 * @brief Own the device worker and optionally refresh its shading state between frames.
 * @details Both callbacks refer to the same worker. Only a synchronous cache holder may
 * update it, after every dispatch and readback of the previous frame has completed.
 */
struct TraceTileRenderer {
    /**
     * @brief Dispatch fresh paths and merge the completed tile into the caller's output.
     */
    TraceTileDispatch dispatch_;

    /**
     * @brief Update shading only. Return false when the device must be recreated.
     */
    std::function<bool(const TraceSceneUpdate&)> update_{};

    /**
     * @brief Check whether the worker initialized successfully.
     * @return True if a tile submission is available.
     */
    explicit operator bool() const noexcept {
        return bool(dispatch_);
    }
};

/**
 * @brief Create a Metal device integrator for scenes supported by its material and light kernels.
 * @param primitives Prepared scene geometry.
 * @param packed Immutable shading inputs shared across device attempts.
 * @param options Render frame size, seed, and sampling work limits.
 * @param nodes Software BVH, empty for hardware ray tracing.
 * @param native Whether to use the hardware intersector.
 * @param device Backend-local device index.
 * @param stop Cancellation during scene upload.
 * @return A tile renderer, or an empty function when cancelled.
 */
[[nodiscard]] TraceTileRenderer MakeMetalPathTracer(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    bool                            native,
    unsigned                        device,
    TraceStopToken                  stop);

/**
 * @brief Create a Vulkan device integrator for compatible captured scenes.
 * @param primitives Prepared scene geometry.
 * @param packed Immutable shading inputs shared across device attempts.
 * @param options Frame size, sampling seed and dispatch limits.
 * @param nodes Software BVH, empty for hardware ray queries.
 * @param native Whether to use Vulkan's hardware acceleration structure.
 * @param device Backend-local device index.
 * @param stop Cancellation during scene packing and transfer.
 * @return A tile renderer, or an empty function when cancelled.
 */
[[nodiscard]] TraceTileRenderer MakeVulkanPathTracer(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    bool                            native,
    unsigned                        device,
    TraceStopToken                  stop);

/**
 * @brief Create a Metal query device and upload the immutable scene.
 * @param primitives Triangles in stable submission order.
 * @param nodes Software acceleration structure. Can be empty for native ray tracing.
 * @param native Whether to require Metal ray tracing support.
 * @param device Backend-local device index.
 * @return A batch function owning GPU resources.
 * @throws std::runtime_error If Metal cannot initialize the requested path.
 */
[[nodiscard]] TraceQueries MakeMetalTracer(
    std::span<const TracePrimitive> primitives,
    std::span<const TraceNode>      nodes,
    bool                            native,
    unsigned                        device);

/**
 * @brief Create a Vulkan query device and upload the immutable scene.
 * @param primitives Triangles in stable submission order.
 * @param nodes Software acceleration structure. Can be empty for native ray tracing.
 * @param native Whether to require Vulkan ray query support.
 * @param device Backend-local device index.
 * @return A batch function owning GPU resources.
 * @throws std::runtime_error If Vulkan cannot initialize the requested path.
 */
[[nodiscard]] TraceQueries MakeVulkanTracer(
    std::span<const TracePrimitive> primitives,
    std::span<const TraceNode>      nodes,
    bool                            native,
    unsigned                        device);

/**
 * @brief Create a CUDA query device with the software BVH.
 * @param primitives Triangles in stable submission order.
 * @param nodes Software acceleration structure.
 * @param device Backend-local device index.
 * @return A batch function owning GPU resources.
 * @throws std::runtime_error If CUDA cannot initialize the device.
 */
[[nodiscard]] TraceQueries MakeCudaTracer(
    std::span<const TracePrimitive> primitives,
    std::span<const TraceNode>      nodes,
    unsigned                        device);

/**
 * @brief Open a CUDA path integrator for a compatible scene.
 * @param primitives Prepared scene geometry.
 * @param packed Immutable shading inputs shared across device attempts.
 * @param options Frame size, random seed and workload limits.
 * @param nodes Threaded software BVH.
 * @param device CUDA device ordinal.
 * @param stop Cancellation during setup.
 * @return Owning tile callback, or an empty function when cancelled.
 */
[[nodiscard]] TraceTileRenderer MakeCudaPathTracer(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    unsigned                        device,
    TraceStopToken                  stop);

/**
 * @brief Create a Direct3D query device with the software BVH.
 * @param primitives Triangles in stable submission order.
 * @param nodes Software acceleration structure.
 * @param device Backend-local device index.
 * @return A batch function owning GPU resources.
 * @throws std::runtime_error If Direct3D cannot initialize the device.
 */
[[nodiscard]] TraceQueries MakeDirectXTracer(
    std::span<const TracePrimitive> primitives,
    std::span<const TraceNode>      nodes,
    unsigned                        device);

/**
 * @brief Create the Direct3D shader path integrator for a compatible scene.
 * @param primitives Prepared scene geometry.
 * @param packed Immutable shading inputs shared across device attempts.
 * @param options Frame size, random seed and workload limits.
 * @param nodes Threaded software BVH.
 * @param device DXGI adapter index.
 * @param stop Cancellation during setup.
 * @return Owning tile callback, or an empty function when cancelled.
 */
[[nodiscard]] TraceTileRenderer MakeDirectXPathTracer(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    unsigned                        device,
    TraceStopToken                  stop);

/**
 * @brief Enumerate Metal adapters for a requested traversal mode.
 * @param native Whether to require hardware ray tracing.
 * @return Runtime device descriptors.
 */
[[nodiscard]] std::vector<TraceDeviceInfo> ListMetalTraceDevices(bool native);

/**
 * @brief Enumerate Vulkan adapters for a requested traversal mode.
 * @param native Whether to require an inline Vulkan ray-query pipeline.
 * @return Runtime device descriptors.
 */
[[nodiscard]] std::vector<TraceDeviceInfo> ListVulkanTraceDevices(bool native);

/**
 * @brief Enumerate devices exposed by the optional CUDA driver.
 * @return Runtime device descriptors.
 */
[[nodiscard]] std::vector<TraceDeviceInfo> ListCudaTraceDevices();

/**
 * @brief Enumerate Direct3D 11 compute adapters through DXGI.
 * @return Runtime device descriptors.
 */
[[nodiscard]] std::vector<TraceDeviceInfo> ListDirectXTraceDevices();

/**
 * @brief Perform asynchronous browser adapter discovery from an Emscripten event-loop call.
 */
void InitializeWebGpuTraceDevices();

/**
 * @brief Read descriptors after browser discovery has completed.
 * @return Compatible devices from the cached browser inventory.
 */
[[nodiscard]] std::vector<TraceDeviceInfo> ListWebGpuTraceDevices();

/**
 * @brief Create the selected browser GPU's software BVH intersector.
 * @param primitives Captured world triangles.
 * @param nodes Threaded BVH nodes.
 * @param index Browser-local device index.
 * @return Query callable using the WebGPU runtime.
 */
[[nodiscard]] TraceQueries MakeWebGpuTracer(
    std::span<const TracePrimitive> primitives,
    std::span<const TraceNode>      nodes,
    unsigned                        index);

/**
 * @brief Create a cooperative WebGPU path integrator for a supported captured scene.
 * @param primitives Prepared scene geometry.
 * @param packed Immutable shading inputs shared across device attempts.
 * @param options Frame size, sampling limits and seed.
 * @param nodes Threaded software BVH.
 * @param index Browser-local adapter index.
 * @param stop Cancellation during setup.
 * @return An owning tile callback, or an empty function when cancelled.
 */
[[nodiscard]] TraceTileRenderer MakeWebGpuPathTracer(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    unsigned                        index,
    TraceStopToken                  stop);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_DEVICE_H
