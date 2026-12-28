/**
 * @file trace-frame-cache.h
 * @brief Retain one CPU or native acceleration structure and its matching uploads.
 */

#ifndef NXR_RENDER_NERION_TRACER_TRACE_FRAME_CACHE_H
#define NXR_RENDER_NERION_TRACER_TRACE_FRAME_CACHE_H

#include "trace-device.h"
#include "trace-device-scene.h"

#include <mutex>

namespace XOS::Nerion::Detail {

/**
 * @brief Lease an exclusive CPU hierarchy or device worker between synchronous frames.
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
     * @brief Software traversal nodes retained only for the host integrator.
     */
    std::vector<TraceNode> nodes_;

    /**
     * @brief Retain a single immutable distribution, independent of triangle positions.
     * @details A weak atlas identity prevents pointer reuse after a scene is unloaded.
     */
    std::weak_ptr<const Texture>              environment_;
    glm::vec4                                 rotation_{};
    std::shared_ptr<const std::vector<float>> environment_cdf_;

    /**
     * @brief Match or build the importance weights before selecting a traversal device.
     * @param scene Fresh synchronous capture under the exclusive cache lock.
     * @throws std::invalid_argument For non-finite incident radiance.
     */
    void PrepareEnvironment(TraceScene& scene);

    /**
     * @brief Check out the CPU hierarchy only if all world triangles and their order match.
     * @param primitives Current deformed world geometry.
     * @param nodes Empty frame-local traversal storage receiving the previous hierarchy.
     * @return True if the next render can skip rebuilding the BVH.
     */
    [[nodiscard]] bool TakeCpu(
        std::span<const TracePrimitive> primitives,
        std::vector<TraceNode>&         nodes) noexcept;

    /**
     * @brief Return the immutable CPU traversal data after the last worker has finished.
     * @param primitives Completed frame's deformed triangles.
     * @param nodes Matching BVH storage.
     */
    void StoreCpu(
        std::vector<TracePrimitive>&& primitives,
        std::vector<TraceNode>&&      nodes) noexcept;

    /**
     * @brief Borrow a compatible renderer exclusively, dropping any stale device resources.
     * @param device Adapter selected for this frame.
     * @param options Dimensions, seed and path length encoded in the pipeline.
     * @param primitives Ordered world-space geometry.
     * @param packed Shading, lighting and projection records.
     * @return Exclusive worker or empty on a cache miss. A failed job cannot be reused.
     * @throws std::exception If new device inputs cannot be uploaded.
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
