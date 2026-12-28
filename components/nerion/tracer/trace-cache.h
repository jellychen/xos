/**
 * @file trace-cache.h
 * @brief One document's bounded world-space geometry and acceleration buffers.
 */

#ifndef NXR_TRACER_TRACE_CACHE_H
#define NXR_TRACER_TRACE_CACHE_H

#include "trace-node.h"
#include "trace-scene.h"

#include <mutex>

namespace XOS::Nerion {
namespace Detail {

/**
 * @brief Identity and packed ranges of one immutable mesh revision.
 */
struct TraceRange {
    /**
     * @brief Weak identity avoids retaining edited or deleted source meshes.
     */
    std::weak_ptr<const Geometry> geometry_;
    Matrix                        model_;
    DrawRange                     range_;
    std::size_t                   first_vertex_{}, vertices_{}, first_face_{}, faces_{};
};

}  // namespace Detail

/**
 * @brief Exclusive worker scratch reused between submissions, never a cache of final pixels.
 * @details The owner holds the mutex from validation until publication. Overlapping jobs bypass
 * this cache. Only fully prepared geometry can be retained. Interactive callers may keep
 * that geometry when sampling is interrupted, without retaining the accumulation itself.
 */
class TraceCache final {
public:

    /**
     * @brief Release the reservation shared by all open documents.
     */
    ~TraceCache();

    /**
     * @brief Attempt to reuse the previous frame and prepare any changed triangle ranges.
     * @param scene New capture with fresh material and lighting packets.
     * @param backend Adapter chosen for this job.
     * @param stop Checked while updating mesh ranges.
     * @return Whether the new buffers can be retained.
     */
    [[nodiscard]] bool
    Prepare(Detail::TraceScene& scene, TraceBackend backend, TraceStopToken stop);

    /**
     * @brief Publish world streams only after the renderer has finished reading them.
     * @param scene Worker-owned snapshot with all geometry expanded.
     * @param nodes Built or reused software traversal tree.
     */
    void Store(Detail::TraceScene& scene, std::vector<Detail::TraceNode>& nodes) noexcept;

    /**
     * @brief Discard an incomplete, invalidated or oversized snapshot.
     */
    void Clear() noexcept;

    /**
     * @brief Nonblocking acquisition protects the active job from concurrent submissions.
     */
    std::mutex mutex_;

    /**
     * @brief Native acceleration belongs to the Metal backend and never crosses adapters.
     */
    std::shared_ptr<void> metal_;
    std::size_t           metal_bytes_{};

    /**
     * @brief Changed face intervals in triangle units for a native refit.
     */
    std::vector<std::pair<std::size_t, std::size_t>> dirty_;

    /**
     * @brief Reused software BVH for the compute and CPU backends.
     */
    std::vector<Detail::TraceNode> nodes_;

private:

    /**
     * @brief Reuse an identical mesh layout or replace a bounded number of edited faces.
     * @param scene Current capture supplying the draw records.
     * @param stop Cancellation flag checked during refit.
     * @return False if a full rebuild is required.
     */
    bool Update(Detail::TraceScene& scene, TraceStopToken stop);

    /**
     * @brief Only cache geometry. Materials, textures, lights and cameras are always recaptured.
     */
    std::vector<Detail::TraceRange>     ranges_;
    std::vector<Detail::TracePrimitive> primitives_;
    std::vector<Detail::TraceFace>      faces_;
    std::vector<Detail::TraceVertex>    vertices_;
    TraceBackend                        backend_{TraceBackend::AUTO};
    unsigned                            refits_{};
    bool                                valid_{};

    /**
     * @brief Bytes charged to the shared inactive storage limit.
     */
    std::size_t reserved_{};
};

}  // namespace XOS::Nerion

#endif  // NXR_TRACER_TRACE_CACHE_H
