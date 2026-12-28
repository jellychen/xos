/**
 * @file smooth.cc
 * @brief Applies a simultaneous one-ring Laplacian relaxation step.
 */

#include "kernel.h"
#include "operations.h"
#include "sculpter/stroke/batch.h"

#include <algorithm>
#include <cstdint>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Applies a simultaneous one-ring Laplacian relaxation step.
 * @param input Vertex measurements in the unreflected brush frame.
 * @return Displacement in local model units before reflection.
 */
glm::dvec3 Smooth(const Input& input) noexcept {
    return input.relaxation_ * input.strength_;
}

/**
 * @brief Apply simultaneous passes with unchanged boundary and mask conditions.
 * @param remaining Fractional number of passes after the initial displacement.
 * @param source Read-only input, including fixed neighbors outside the brush.
 * @param footprint Holds the first pass and receives accumulated position deltas.
 */
void SmoothIterations(const SculptMesh& source, Footprint& footprint, double remaining) {
    if (remaining <= 0) {
        return;
    }

    /*
     * Reuse the per-stroke sparse directory. Only the general kernel owns hits
     * here. A slot from an earlier dab must match the current vertex as well
     * as the current range before it can contribute to a neighbor average.
     */
    auto& hits  = footprint.hits_;
    auto& slots = footprint.draw_slots_;
    slots.Resize(source.VerticesSize());
    for (size_t i = 0; i < hits.size(); ++i) {
        slots.Touch(hits[i].vertex_.Index()) = static_cast<std::uint32_t>(i);
    }

    /*
     * Each pass reads a frozen set of deltas. No worker may see another
     * vertex's new value before the whole neighborhood finishes the pass.
     */
    std::vector<glm::dvec3> next(hits.size());
    while (remaining > 0) {
        const double amount = std::min(remaining, 1.0);
        SculptFor(hits.size(), 512, [&](size_t i) {
            const auto& hit = hits[i];
            const bool  rim = source.rings_->IsBoundary(hit.vertex_);
            glm::dvec3  offsets(0.);
            unsigned    count = 0;
            for (auto h : source.rings_->Fan(hit.vertex_)) {
                if (rim && !source.rings_->RimEdge(hit.vertex_, h)) {
                    continue;
                }
                const auto vertex = source.rings_->ToVertex(h);
                const auto slot   = slots.Get(vertex.Index());
                if (slot < hits.size() && hits[slot].vertex_ == vertex) {
                    offsets += hits[slot].delta_;
                }
                ++count;
            }
            next[i] = hit.delta_;
            if (count) {
                const auto correction = hit.relaxation_ + offsets / double(count) - hit.delta_;
                next[i] += correction * (amount * hit.peak_ * hit.freedom_);
            }
        });
        for (size_t i = 0; i < hits.size(); ++i) {
            hits[i].delta_ = next[i];
        }
        remaining -= amount;
    }
}

}
