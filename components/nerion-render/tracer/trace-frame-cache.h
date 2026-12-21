/**
 * @file trace-frame-cache.h
 * @brief Retain one native acceleration structure and its matching device uploads.
 */

#ifndef NXR_RENDER_NERION_TRACER_TRACE_FRAME_CACHE_H
#define NXR_RENDER_NERION_TRACER_TRACE_FRAME_CACHE_H

#include "trace-device.h"
#include "trace-device-scene.h"

#include <mutex>

namespace XOS::Nerion::Detail {

/**
 * @brief Rent an exclusive device pipeline between synchronous frames of one renderer.
 * @details A busy cache is bypassed. CPU workers and GPU kernels always generate fresh
 * paths. No rendered colors, skeletal bindings or application objects are cached.
 */
struct TraceFrameCache {
    /**
     * @brief Exclusive access includes dispatch and readback because buffers are mutable.
     */
    std::mutex mutex_;

    /**
     * @brief Previous adapter identity and dispatch constants captured by the device.
     */
    TraceDeviceInfo device_;
    glm::uvec4      frame_{};

    /**
     * @brief Hold exact input bytes to detect pose, camera, lighting and material edits.
     */
    std::vector<TracePrimitive> primitives_;
    TraceDeviceScene            packed_;

    /**
     * @brief Retain the submitted tile renderer and its GPU resources after successful jobs.
     */
    TraceTileRenderer render_;

    /**
     * @brief Borrow a compatible renderer exclusively, dropping any stale device resources.
     * @param device Adapter selected for this frame.
     * @param options Dimensions, seed and path length encoded in the pipeline.
     * @param primitives Ordered world-space geometry.
     * @param packed Shading, lighting and projection records.
     * @return Tile function or empty on a cache miss. The slot stays empty on job failure.
     */
    [[nodiscard]] TraceTileRenderer Take(
        const TraceDeviceInfo&          device,
        const TraceOptions&             options,
        std::span<const TracePrimitive> primitives,
        const TraceDeviceScene&         packed);

    /**
     * @brief Transfer the complete frame inputs and device back after successful readback.
     * @param primitives Geometry owned by the completed job.
     * @param packed Device inputs owned by the completed job.
     * @param render Callable retaining the adapter and its resources.
     */
    void Store(
        std::vector<TracePrimitive>&& primitives,
        TraceDeviceScene&&            packed,
        TraceTileRenderer&&           render);
};

}

#endif
