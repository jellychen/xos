/**
 * @file subdivision-uv.cc
 * @brief Barycentric per-corner and per-vertex UVs in the exact child quad order.
 */

#include "subdivision-consecutiveness.h"

#include "base/parallel/parallel.h"

#include <algorithm>

namespace XOS::TS::Parallel {

/**
 * @brief Evaluates chart samples on an existing level without welding equal geometric indices.
 * @param input Parent texture samples in control order.
 * @param output Destination, which may also own the input until the last read.
 * @param parallel Permit the same compile-time worker policy as position evaluation.
 * @return True for empty or complete finite channels.
 */
bool Detail::RefinementLevel::InterpolateUV(
    const SubdivisionUV& input,
    SubdivisionChannels& output,
    bool                 parallel) const {
    if (!input.Valid(vertex_count_, corners_.size())) {
        return false;
    }
    SubdivisionChannels child;
    const auto          visit = [parallel](size_t count, const auto& work) {
        if (parallel) {
            Base::ParallelFor(count, 1024, work);
        } else {
            for (size_t i = 0; i < count; ++i) {
                work(i);
            }
        }
    };

    /*
     * The geometric buffer orders old vertices, face points, then directed edge points.
     * Keep original coordinates at old vertices, even if their XYZ stencil is smooth.
     */
    const size_t faces = face_offsets_.size() - 1;
    if (!input.vertices_.empty()) {
        child.vertices_.Resize(OutputSize());
        auto* vertices = child.vertices_.Data();
        std::copy(input.vertices_.begin(), input.vertices_.end(), vertices);
        visit(faces, [&](size_t f) {
            const auto first = face_offsets_[f], last = face_offsets_[f + 1];
            glm::dvec2 sum(0);
            for (auto i = first; i < last; ++i) {
                sum += glm::dvec2(input.vertices_[corners_[i]]);
            }
            vertices[vertex_count_ + f] = glm::vec2(sum / double(last - first));
        });
        visit(edges_.size(), [&](size_t e) {
            const auto [a, b] = edges_[e].ends_;
            vertices[vertex_count_ + faces + e] =
                input.vertices_[a] * 0.5f + input.vertices_[b] * 0.5f;
        });
    }

    /*
     * Each parent corner owns one output quad. Regular quads rotate that child
     * into its original parameter quadrant. Extraordinary faces start at slot zero.
     */
    if (!input.corners_.empty()) {
        child.corners_.Resize(4 * corners_.size());
        auto* values = child.corners_.Data();
        visit(faces, [&](size_t f) {
            const auto first = face_offsets_[f], last = face_offsets_[f + 1];
            glm::dvec2 sum(0);
            for (auto i = first; i < last; ++i) {
                sum += glm::dvec2(input.corners_[i]);
            }
            const glm::vec2 center(sum / double(last - first));
            auto previous = input.corners_[last - 1] * 0.5f + input.corners_[first] * 0.5f;
            for (auto i = first; i < last; ++i) {
                const auto corner     = input.corners_[i];
                const auto next       = input.corners_[i + 1 == last ? first : i + 1];
                const auto middle     = corner * 0.5f + next * 0.5f;
                const auto start      = last - first == 4 ? i - first : 0;
                auto*      quad       = values + 4 * i;
                quad[start]           = corner;
                quad[(start + 1) & 3] = middle;
                quad[(start + 2) & 3] = center;
                quad[(start + 3) & 3] = previous;
                previous              = middle;
            }
        });
    }
    output = std::move(child);
    return true;
}

/**
 * @brief Reuses the installed connectivity and publishes UVs after the last successful level.
 * @param uv Control vertex and face-local texture coordinates.
 * @param parallel Allow worker batches when enabled by the compiler.
 * @return Whether the plan and both domains were valid.
 */
bool SubdivisionConsecutiveness::SetUV(const SubdivisionUV& uv, bool parallel) {
    if (!IsTopoBuilded()) {
        return false;
    }
    SubdivisionChannels result;
    if (!uv.Empty()) {
        auto input = uv;
        for (const auto& level : levels_) {
            if (!level.InterpolateUV(input, result, parallel)) {
                return false;
            }
            input = result.View();
        }
    }
    uv_ = std::move(result);
    return true;
}

}
