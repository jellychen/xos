/**
 * @file trace-frame-cache.cc
 * @brief Compare native device inputs before reusing GPU work buffers.
 */

#include "trace-frame-cache.h"

#include <cstring>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Compare packed GPU bytes, including sign bits and bit-cast integer fields.
 * @tparam Range Contiguous shader element storage.
 * @param left Previous input.
 * @param right Proposed input.
 * @return True for identical byte sequences, including two empty ranges.
 */
template <typename Range>
bool SameBytes(const Range& left, const Range& right) noexcept {
    return left.size() == right.size() &&
           (left.empty() ||
            std::memcmp(left.data(), right.data(), left.size() * sizeof(left[0])) == 0);
}

}

/**
 * @brief Validate adapter identity and every uploaded stream before reusing the command queue.
 * @param device Newly selected device.
 * @param options Controls used at device creation.
 * @param primitives Deformed and transformed triangle positions.
 * @param packed All other inputs to device integration.
 * @return Exclusive rendering function or an empty handle.
 */
TraceTileRenderer TraceFrameCache::Take(
    const TraceDeviceInfo&          device,
    const TraceOptions&             options,
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed) {
    /*
     * Cheap identity, uniform and material checks precede the large geometry streams.
     * Environment atlases are immutable shared objects. Keep their owners alive.
     */
    const glm::uvec4 frame{
        options.size_.width_, options.size_.height_, options.seed_, options.max_bounces_};
    if (render_ && device_.backend_ == device.backend_ && device_.index_ == device.index_ &&
        device_.uuid_ == device.uuid_ && device_.luid_ == device.luid_ &&
        device_.name_ == device.name_ && frame_ == frame &&
        /*
         * A bank's byte length uniquely identifies the stride and plane count
         * only within one lens mode. The view comparison below includes the lens.
         */
        packed_.film_.Procedural() == packed.film_.Procedural() &&
        packed_.film_.Data().size() == packed.film_.Data().size() &&
        packed_.light_count_ == packed.light_count_ &&
        packed_.shader_features_ == packed.shader_features_ &&

        /*
         * Indexed image bytes live outside the vertex records. A replacement of
         * equal extent must invalidate the retained GPU argument buffer as well.
         */
        packed_.images_ == packed.images_ && packed_.environment_ == packed.environment_ &&
        packed_.sky_ == packed.sky_ && SameBytes(packed_.view_, packed.view_) &&
        SameBytes(packed_.lighting_, packed.lighting_) &&
        SameBytes(packed_.materials_, packed.materials_) &&
        SameBytes(primitives, std::span<const TracePrimitive>{primitives_}) &&
        SameBytes(packed_.vertices_, packed.vertices_) &&
        SameBytes(packed_.faces_, packed.faces_) &&
        SameBytes(packed_.environment_cdf_, packed.environment_cdf_)) {
        return std::exchange(render_, {});
    }

    /*
     * Release old allocations before building a different acceleration structure.
     */
    render_     = {};
    packed_     = {};
    primitives_ = std::vector<TracePrimitive>{};
    device_     = device;
    frame_      = frame;
    return {};
}

/**
 * @brief Reuse the frame's allocations by moving its buffers after integration.
 * @param primitives World-space triangles transferred from the completed snapshot.
 * @param packed Immutable shading records matching the device buffers.
 * @param render Callable retaining the completed device.
 */
void TraceFrameCache::Store(
    std::vector<TracePrimitive>&& primitives,
    TraceDeviceScene&&            packed,
    TraceTileRenderer&&           render) {
    primitives_ = std::move(primitives);
    packed_     = std::move(packed);
    render_     = std::move(render);
}

}
