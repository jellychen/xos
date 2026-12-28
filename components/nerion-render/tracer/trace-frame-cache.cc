/**
 * @file trace-frame-cache.cc
 * @brief Compare native device inputs before reusing GPU work buffers.
 */

#include "trace-frame-cache.h"
#include "trace-environment.h"
#include "trace-scene-update.h"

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
 * @brief Reuse one importance distribution for a fixed HDR atlas and sky orientation.
 * @param scene Fresh capture receiving shared weights for CPU sampling or GPU upload.
 * @throws std::invalid_argument If the incident radiance contains non-finite values.
 */
void TraceFrameCache::PrepareEnvironment(TraceScene& scene) {
    scene.environment_cdf_.reset();
    if (!scene.environment_ || !(scene.environment_intensity_ > 0) ||
        scene.environment_->GetImage().size_ == PixelSize{1, 1}) {
        environment_.reset();
        environment_cdf_.reset();
        return;
    }
    /*
     * The sampler integrates unscaled radiance. All positive gains, camera
     * poses and independent background maps share the same sampling weights.
     */
    if (environment_.lock() != scene.environment_ || rotation_ != scene.environment_rotation_) {
        environment_cdf_ = TraceEnvironment{scene, {}}.TakeDistribution();
        environment_     = scene.environment_;
        rotation_        = scene.environment_rotation_;
    }
    scene.environment_cdf_ = environment_cdf_;
}

/**
 * @brief Borrow a CPU tree only for the exact same sequence of world-space triangles.
 * @param primitives Current positions after morphing, skinning and all object transforms.
 * @param nodes Frame-local destination for the completed tree.
 * @return True when the previous CPU hierarchy is eligible for reuse.
 */
bool TraceFrameCache::TakeCpu(
    std::span<const TracePrimitive> primitives,
    std::vector<TraceNode>&         nodes) noexcept {
    /*
     * Retain only one acceleration structure per renderer. Device materials
     * and textures can be released before any new CPU allocations.
     */
    if (render_) {
        render_ = {};
        packed_ = {};
    }
    const bool reuse =
        !nodes_.empty() && SameBytes(primitives, std::span<const TracePrimitive>{primitives_});
    if (reuse) {
        nodes = std::move(nodes_);
    }
    nodes_      = std::vector<TraceNode>{};
    primitives_ = std::vector<TracePrimitive>{};
    return reuse;
}

/**
 * @brief Transfer the finished hierarchy without copying geometry or frame pixels.
 * @param primitives Final world-space input sequence.
 * @param nodes Matching tree in traversal order.
 */
void TraceFrameCache::StoreCpu(
    std::vector<TracePrimitive>&& primitives,
    std::vector<TraceNode>&&      nodes) noexcept {
    primitives_ = std::move(primitives);
    nodes_      = std::move(nodes);
}

/**
 * @brief Check device identity and world geometry before patching shading records.
 * @param device Newly selected device.
 * @param options Frame dimensions, sample seed and bounce controls.
 * @param primitives Deformed and transformed triangle positions.
 * @param packed New device shading inputs.
 * @return Exclusive rendering function or an empty worker on a cache miss.
 * @throws std::exception When a device input update fails.
 */
TraceTileRenderer TraceFrameCache::Take(
    const TraceDeviceInfo&          device,
    const TraceOptions&             options,
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed) {
    const glm::uvec4 frame{
        options.size_.width_, options.size_.height_, options.seed_, options.max_bounces_};

    /*
     * Remove the worker before touching a GPU buffer. A rejected update or an
     * exception must never publish a partially modified scene to another frame.
     */
    auto       worker   = std::exchange(render_, {});
    const auto previous = std::move(packed_);
    const auto geometry = std::move(primitives_);
    nodes_              = std::vector<TraceNode>{};
    if (worker && device_.backend_ == device.backend_ && device_.index_ == device.index_ &&
        device_.uuid_ == device.uuid_ && device_.luid_ == device.luid_ &&
        device_.name_ == device.name_ &&
        SameBytes(primitives, std::span<const TracePrimitive>{geometry})) {
        const TraceSceneUpdate changes{previous, packed, options};
        const bool             same = !changes.HasUploads() && frame_ == frame &&
                          previous.light_count_ == packed.light_count_ &&
                          previous.shader_features_ == packed.shader_features_;
        if (same || (worker.update_ && worker.update_(changes))) {
            frame_ = frame;
            return worker;
        }
    }

    /*
     * The old renderer, its host mirrors and any CPU tree must be gone before
     * allocating a new acceleration structure on the selected adapter.
     */
    device_ = device;
    frame_  = frame;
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
