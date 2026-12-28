/**
 * @file trace-cache.cc
 * @brief Reuse immutable draw ranges across stills, refitting unchanged topology.
 */
#include "trace-cache.h"

#include "trace-hit.h"
#include "tracer.h"

#include <algorithm>
#include <atomic>
#include <utility>

namespace XOS::Nerion {
namespace {

using namespace Detail;

/**
 * @brief Cap inactive retained storage per document, including native acceleration storage.
 */
constexpr std::size_t kCacheBytes = 128u << 20;

/**
 * @brief Bound aggregate retained memory without a global registry or cross-document lock.
 */
constexpr std::size_t    kTotalBytes = 256u << 20;
std::atomic<std::size_t> retainedBytes{};

/**
 * @brief Reject sources whose positions or participation depend on mutable shading or animation.
 * @param draw Snapshot of a single render packet.
 * @return Whether geometry identity, draw interval and transform fully identify this packet.
 */
bool Reusable(const Draw& draw) {
    const auto* surface = draw.Material().Surface();
    return draw.geometry_->Topology() == PrimitiveTopology::TRIANGLES && !draw.Wireframe() &&
           draw.Material().color_write_ && draw.Morph().empty() && draw.Palette().empty() &&
           !(surface && surface->displacement_map_);
}

/**
 * @brief Recompute leaf bounds and merge both children in reverse preorder.
 * @param nodes Existing software tree with invariant leaf IDs.
 * @param primitives Updated world-space triangle positions.
 * @param stop Abort the unpublished tree on cancellation.
 */
void Refit(
    std::span<TraceNode>            nodes,
    std::span<const TracePrimitive> primitives,
    TraceStopToken                  stop) {
    for (auto i = nodes.size(); i-- > 0;) {
        if ((i & 4095u) == 0 && stop.stop_requested()) {
            return;
        }
        auto& node = nodes[i];
        if (node.primitive_ == TraceHit::miss_) {
            const auto& left  = nodes[i + 1];
            const auto& right = nodes[left.escape_];
            node.minimum_     = glm::min(left.minimum_, right.minimum_);
            node.maximum_     = glm::max(left.maximum_, right.maximum_);
        } else {
            const auto& p = primitives[node.primitive_].positions_;
            node.minimum_ = glm::vec3{glm::min(p[0], glm::min(p[1], p[2]))};
            node.maximum_ = glm::vec3{glm::max(p[0], glm::max(p[1], p[2]))};
        }
    }
}

}  // namespace

/**
 * @brief Return an initially empty, independently owned document cache.
 */
std::shared_ptr<TraceCache> Tracer::CreateCache() {
    return std::make_shared<TraceCache>();
}

/**
 * @brief Return the exact amount charged by the last successful job.
 */
TraceCache::~TraceCache() {
    Clear();
}

/**
 * @brief Remove cached geometry and release backend references immediately.
 */
void TraceCache::Clear() noexcept {
    decltype(ranges_){}.swap(ranges_);
    decltype(dirty_){}.swap(dirty_);
    decltype(nodes_){}.swap(nodes_);
    decltype(faces_){}.swap(faces_);
    decltype(vertices_){}.swap(vertices_);
    decltype(primitives_){}.swap(primitives_);
    metal_.reset();
    metal_bytes_ = 0;
    if (reserved_) {
        retainedBytes.fetch_sub(std::exchange(reserved_, 0), std::memory_order_relaxed);
    }
    refits_ = 0;
    valid_  = false;
}

/**
 * @brief Replace changed packets only if their output fits in the prior mesh intervals.
 * @param scene Frame containing current materials and placements.
 * @param stop Cancellation token for geometry and BVH work.
 * @return True for a complete match or a successful partial update.
 */
bool TraceCache::Update(TraceScene& scene, TraceStopToken stop) {
    if (ranges_.size() != scene.draws_.size() || primitives_.empty()) {
        return false;
    }
    // Check all affected ranges before allocating temporary packets. A late incompatible draw
    // should not make an import or full-scene edit pay for both a refit and a full rebuild.
    std::vector<std::size_t> edits;
    std::size_t              changed = 0;
    for (std::size_t i = 0; i < ranges_.size(); ++i) {
        const auto& draw  = scene.draws_[i];
        const auto& old   = ranges_[i];
        const auto  range = draw.NativeRange();
        if (old.geometry_.lock() == draw.geometry_ && old.model_ == draw.model_ &&
            old.range_.first_ == range.first_ && old.range_.count_ == range.count_) {
            continue;
        }

        // Bound refit cost and periodically recover spatial coherence after large movements.
        changed += old.faces_;
        if (refits_ >= 16 || changed > primitives_.size() / 3 ||
            draw.geometry_->Vertices().size() != old.vertices_ ||
            range.count_ != old.range_.count_ || stop.stop_requested()) {
            return false;
        }
        edits.push_back(i);
    }
    for (const auto i : edits) {
        const auto& draw = scene.draws_[i];
        auto&       old  = ranges_[i];
        TraceScene  local;
        local.draws_.push_back(draw);
        PrepareTraceGeometry(local, stop);
        if (stop.stop_requested() || local.faces_.size() != old.faces_ ||
            local.vertices_.size() != old.vertices_) {
            return false;
        }
        for (auto& face : local.faces_) {
            face.draw_ = static_cast<std::uint32_t>(i);
            for (auto& vertex : face.vertices_) {
                vertex += static_cast<std::uint32_t>(old.first_vertex_);
            }
        }
        std::ranges::copy(local.vertices_, vertices_.begin() + old.first_vertex_);
        std::ranges::copy(local.faces_, faces_.begin() + old.first_face_);
        std::ranges::copy(local.primitives_, primitives_.begin() + old.first_face_);
        if (old.faces_) {
            dirty_.emplace_back(old.first_face_, old.faces_);
        }
        old.geometry_ = draw.geometry_;
        old.model_    = draw.model_;
        old.range_    = draw.NativeRange();
    }
    if (!dirty_.empty()) {
        ++refits_;
        Refit(nodes_, primitives_, stop);
    }
    PrepareTraceTables(scene);
    scene.vertices_.swap(vertices_);
    scene.faces_.swap(faces_);
    scene.primitives_.swap(primitives_);
    return true;
}

/**
 * @brief Validate geometry before transferring exclusive ownership to a rendering worker.
 * @param scene Immutable input draws and worker-owned geometry buffers.
 * @param backend Chosen adapter type.
 * @param stop Cancellation token for all preparation.
 * @return Whether to store this submission after completion.
 */
bool TraceCache::Prepare(TraceScene& scene, TraceBackend backend, TraceStopToken stop) {
    const bool eligible = !scene.draws_.empty() && std::ranges::all_of(scene.draws_, Reusable);
    dirty_.clear();
    if (std::exchange(valid_, false) && eligible && backend_ == backend && Update(scene, stop)) {
        return true;
    }
    Clear();
    if (stop.stop_requested()) {
        return false;
    }
    PrepareTraceGeometry(scene, stop);
    if (!eligible || scene.faces_.empty() || stop.stop_requested()) {
        return false;
    }
    backend_ = backend;
    if (scene.primitives_.capacity() * sizeof(TracePrimitive) +
            scene.faces_.capacity() * sizeof(TraceFace) +
            scene.vertices_.capacity() * sizeof(TraceVertex) >
        kCacheBytes) {
        return false;
    }
    ranges_.reserve(scene.draws_.size());
    std::size_t firstFace = 0, firstVertex = 0;
    for (const auto& draw : scene.draws_) {
        auto end = firstFace;
        while (end < scene.faces_.size() && scene.faces_[end].draw_ == ranges_.size()) {
            ++end;
        }
        const auto count = draw.geometry_->Vertices().size();
        ranges_.push_back(
            {draw.geometry_,
             draw.model_,
             draw.NativeRange(),
             firstVertex,
             count,
             firstFace,
             end - firstFace});
        firstFace = end;
        firstVertex += count;
    }
    return true;
}

/**
 * @brief Keep the most recent successful submission within the memory limit.
 * @param scene Rendered geometry to take over.
 * @param nodes Software tree or an empty array on hardware traversal.
 */
void TraceCache::Store(TraceScene& scene, std::vector<TraceNode>& nodes) noexcept {
    const auto bytes = scene.vertices_.capacity() * sizeof(TraceVertex) +
                       scene.primitives_.capacity() * sizeof(TracePrimitive) +
                       scene.faces_.capacity() * sizeof(TraceFace) +
                       ranges_.capacity() * sizeof(TraceRange) +
                       nodes.capacity() * sizeof(TraceNode) +
                       dirty_.capacity() * sizeof(decltype(dirty_)::value_type) + metal_bytes_;
    if (bytes > kCacheBytes) {
        Clear();
        return;
    }
    if (bytes > reserved_) {
        const auto extra = bytes - reserved_;
        auto       used  = retainedBytes.load(std::memory_order_relaxed);
        do {
            if (used > kTotalBytes - extra) {
                Clear();
                return;
            }
        } while (
            !retainedBytes.compare_exchange_weak(used, used + extra, std::memory_order_relaxed));
    } else if (bytes < reserved_) {
        retainedBytes.fetch_sub(reserved_ - bytes, std::memory_order_relaxed);
    }
    reserved_ = bytes;
    valid_    = true;
    nodes_.swap(nodes);
    vertices_.swap(scene.vertices_);
    primitives_.swap(scene.primitives_);
    faces_.swap(scene.faces_);
}
}  // namespace XOS::Nerion
