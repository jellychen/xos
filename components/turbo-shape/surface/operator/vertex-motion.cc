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
 * @brief Clears only the handles used during the last frame.
 */
void VertexMotion::Reset() {
    changes_.clear();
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

    changes_.emplace_back(vertex, target);
}

/**
 * @brief Writes the requested points in order. Repeated handles keep their final target.
 * @return False for an empty request, invalid handle or nonfinite coordinate.
 */
bool VertexMotion::Apply() {
    if (!valid_ || changes_.empty()) {
        return false;
    }
    /*
     * Detach shared pages before the first assignment in a batch. A failed
     * allocation then leaves every coordinate untouched. Unique pages stay put.
     */
    if (changes_.size() > 1) {
        for (const auto& [v, p] : changes_) {
            const auto& from = source_.GetPosition(v);
            if (from[0] != p[0] || from[1] != p[1] || from[2] != p[2]) {
                static_cast<void>(source_.vpoint_(v));
            }
        }
    }
    for (const auto& [v, p] : changes_) {
        source_.SetPosition(v, p);
    }
    return true;
}

}
