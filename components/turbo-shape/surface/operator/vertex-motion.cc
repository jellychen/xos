/**
 * @file vertex-motion.cc
 * @brief Applies local position changes without owning history or testing other surfaces.
 */

#include "vertex-motion.h"

#include <cmath>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Borrows the active surface. A single point drag needs no mesh-sized scratch space.
 * @param source Live manifold for this operation.
 */
VertexMotion::VertexMotion(Mesh& source) : source_(source) {
}

/**
 * @brief Reserves only the part of a batch that does not fit on the stack.
 * @param count Expected number of vertex requests.
 */
void VertexMotion::Reserve(size_t count) {
    if (count > local_.size()) {
        overflow_.reserve(count - local_.size());
    }
}

/**
 * @brief Clears only the handles used during the last frame.
 */
void VertexMotion::Reset() {
    used_ = 0;
    overflow_.clear();
    valid_ = true;
}

/**
 * @brief Records an absolute target. The final request for the same handle wins.
 * @param vertex Live input vertex.
 * @param target Proposed finite coordinate.
 */
void VertexMotion::Set(Vertex vertex, const Point& target) {
    if (!source_.Available(vertex) || !std::isfinite(target[0]) || !std::isfinite(target[1]) ||
        !std::isfinite(target[2])) {
        valid_ = false;
        return;
    }

    if (used_ < local_.size()) {
        local_[used_++] = {vertex, target};
    } else {
        overflow_.emplace_back(vertex, target);
    }
}

/**
 * @brief Writes the requested points in order. Repeated handles keep their final target.
 * @return False for an empty request, invalid handle or nonfinite coordinate.
 */
bool VertexMotion::Apply() {
    if (!valid_ || !used_) {
        return false;
    }

    /*
     * A common face occupies a single page. Sparse plans must detach every
     * changed page before writing any target, even when a handle repeats.
     */
    const std::span<const Change> local(local_.data(), used_);
    const std::span<const Change> overflow(overflow_);
    if (source_.VerticesSize() > kSegmentCellSize && used_ > 1) {
        size_t previous = source_.VerticesSize();
        for (auto batch : {local, overflow}) {
            for (const auto& [vertex, p] : batch) {
                const auto page = vertex.Index() / kSegmentCellSize;
                if (page == previous) {
                    continue;
                }
                const auto& from = source_.GetPosition(vertex);
                if (from[0] != p[0] || from[1] != p[1] || from[2] != p[2]) {
                    static_cast<void>(source_.vpoint_(vertex));
                    previous = page;
                }
            }
        }
    }
    for (auto batch : {local, overflow}) {
        for (const auto& [vertex, p] : batch) {
            source_.vpoint_.Set(vertex, p);
        }
    }
    return true;
}

}
