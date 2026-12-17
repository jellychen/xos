/**
 * @file subdivision-input.cc
 * @brief Validates Soup UV ranges and preserves seam-local samples on simple subdivision.
 */

#include "subdivision-input.h"

#include "soup/face-batches.h"

#include <algorithm>

namespace XOS::TS::Detail {

/**
 * @brief Packs indices and texture corners with identical face traversal and offsets.
 * @param source Input mesh.
 * @param uv Borrowed coordinates. Padded storage can also supply tightly packed corner UVs.
 * @param level Requested number of refinements.
 * @return Whether all buffers and levels fit.
 */
bool SubdivisionInput::Build(const Soup& source, const SubdivisionUV& uv, int level) {
    const auto  starts  = source.FacesVerticesStart().View();
    const auto  counts  = source.FacesVerticesCount().View();
    const auto  indices = source.FacesIndices().View();
    FaceBatches layout;
    if (level < 1 || source.VerticesCount() > UINT32_MAX ||
        !layout.Build(counts, starts, indices.size())) {
        return false;
    }
    const auto total = layout.Offset(layout.Count());
    size_t     size  = total;
    for (int i = 0; i < level; ++i) {
        if (size > UINT32_MAX / 4) {
            return false;
        }
        size *= 4;
    }

    indices_ = indices;
    uv_      = uv;
    if (total != indices.size()) {
        const bool padded = uv.corners_.size() == indices.size();
        indices_buffer_.resize(total);
        if (padded) {
            corners_buffer_.resize(total);
        }
        size_t offset = 0;
        for (size_t i = 0; i < counts.size(); ++i) {
            std::copy_n(indices.data() + starts[i], counts[i], indices_buffer_.data() + offset);
            if (padded) {
                std::copy_n(
                    uv.corners_.data() + starts[i], counts[i], corners_buffer_.data() + offset);
            }
            offset += counts[i];
        }
        indices_ = indices_buffer_;
        if (padded) {
            uv_.corners_ = corners_buffer_;
        }
    }
    return uv_.Valid(source.VerticesCount(), total);
}

/**
 * @brief Assigns linear UV attributes using the already emitted child vertex indices.
 * @param source Parent cage with validated control arrays.
 * @param child Private child in midpoint, corner, midpoint, center order.
 */
void SubdivisionInput::TransferCoplanar(const Soup& source, Soup& child) const {
    if (uv_.Empty()) {
        return;
    }
    auto& vertices = child.VerticesUv();
    auto& corners  = child.FacesVerticesUv();
    if (!uv_.vertices_.empty()) {
        vertices.Resize(child.VerticesCount());
        std::copy(uv_.vertices_.begin(), uv_.vertices_.end(), vertices.Data());
    }
    if (!uv_.corners_.empty()) {
        corners.Resize(child.FacesIndices().Count());
    }

    size_t offset = 0;
    for (auto degree : source.FacesVerticesCount().View()) {
        glm::dvec2 point(0), chart(0);
        for (size_t i = offset; i < offset + degree; ++i) {
            if (!uv_.vertices_.empty()) {
                point += glm::dvec2(uv_.vertices_[indices_[i]]);
            }
            if (!uv_.corners_.empty()) {
                chart += glm::dvec2(uv_.corners_[i]);
            }
        }
        if (!uv_.vertices_.empty()) {
            vertices[child.FacesIndices()[4 * offset + 3]] = glm::vec2(point / double(degree));
        }

        /*
         * Each control side starts a quad whose old corner is its second endpoint.
         * Resolve both edge samples from the same parent face even at a UV seam.
         */
        const glm::vec2 center(chart / double(degree));
        for (size_t i = 0; i < degree; ++i) {
            const auto a = offset + i, b = offset + (i + 1) % degree, c = offset + (i + 2) % degree;
            const auto first = 4 * a;
            if (!uv_.vertices_.empty()) {
                vertices[child.FacesIndices()[first]] =
                    uv_.vertices_[indices_[a]] * 0.5f + uv_.vertices_[indices_[b]] * 0.5f;
            }
            if (!uv_.corners_.empty()) {
                corners[first]     = uv_.corners_[a] * 0.5f + uv_.corners_[b] * 0.5f;
                corners[first + 1] = uv_.corners_[b];
                corners[first + 2] = uv_.corners_[b] * 0.5f + uv_.corners_[c] * 0.5f;
                corners[first + 3] = center;
            }
        }
        offset += degree;
    }
}

}
