/**
 * @file tess.cc
 * @brief Tess for polygon soup.
 */

#include "tess.h"

#include "corner-normals.h"
#include "face-triangles.h"
#include "soup/face-batches.h"
#include "soup/soup.h"
#include "base/parallel/parallel.h"
#include "tessellation/direct-triangles.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS {

namespace {

/**
 * @brief Emits the stable fan for a strictly convex quad in the dominant projection.
 * @param points Source positions.
 * @param loop Four verified source indices.
 * @param triangles Six output slots in original winding.
 * @param direction Unnormalized area vector used for both triangles.
 * @return False to request general clipping or reject degenerate input.
 */
bool EmitQuad(
    std::span<const glm::vec3> points,
    const uint32_t*            loop,
    uint32_t*                  triangles,
    glm::vec3&                 direction) noexcept {
    /*
     * The four oriented subareas must agree on a diagonal. Concavities,
     * crossings and collinear runs are left for the general boundary check.
     */
    const glm::dvec3 origin(points[loop[0]]);
    const auto       b     = glm::dvec3(points[loop[1]]) - origin;
    const auto       c     = glm::dvec3(points[loop[2]]) - origin;
    const auto       d     = glm::dvec3(points[loop[3]]) - origin;
    const auto       first = glm::cross(b, c), second = glm::cross(c, d);
    const auto       sum = first + second;
    direction            = glm::vec3(sum);
    const auto square    = glm::dot(direction, direction);
    if (!(square > 1e-30f) || !std::isfinite(square)) {
        return false;
    }
    const auto magnitude = glm::abs(direction);
    const int  axis      = magnitude.x >= magnitude.y && magnitude.x >= magnitude.z ? 0
                           : magnitude.y >= magnitude.z                             ? 1
                                                                                    : 2;
    const auto turn      = glm::cross(b, d)[axis];
    if (!(first[axis] * second[axis] > 0.0 && turn * (sum[axis] - turn) > 0.0)) {
        return false;
    }

    /*
     * Dropping Y projects to XZ and reverses orientation. Reversing the
     * triangle order keeps corner zero fixed, including on clockwise quads.
     */
    const bool reverse = (direction[axis] < 0.0f) != (axis == 1);
    auto*      left    = triangles + (reverse ? 3 : 0);
    auto*      right   = triangles + (reverse ? 0 : 3);
    left[0] = right[0] = loop[0];
    left[1]            = loop[1];
    left[2] = right[1] = loop[2];
    right[2]           = loop[3];
    direction *= glm::inversesqrt(square);
    return true;
}

}

/**
 * @brief Builds the soup tess from the current inputs.
 * @param soup Shared soup handle.
 * @param hardEdgeAngleDegrees Hard edge angle degrees.
 * @param enableHardEdge Whether to enable hard edge.
 * @param mode Direct keeps collapsed triangles with a finite shading fallback.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupTess::Build(
    std::shared_ptr<Soup> soup,
    float                 hardEdgeAngleDegrees,
    bool                  enableHardEdge,
    TriangulationMode     mode) {
    ResetOutput();

    if (!soup) {
        error_ = "soup must not be null";
        return false;
    }
    if (soup->Empty()) {
        error_ = "soup must not be empty";
        return false;
    }

    if (enableHardEdge && !std::isfinite(hardEdgeAngleDegrees)) {
        error_ = "hard edge angle must be finite";
        return false;
    }
    const auto          points  = soup->Vertices().View();
    const auto          corners = soup->FacesIndices().View();
    const auto          counts  = soup->FacesVerticesCount().View();
    const auto          starts  = soup->FacesVerticesStart().View();
    Detail::FaceBatches layout;
    if (points.size() > UINT32_MAX || !layout.Build(counts, starts, corners.size())) {
        error_ = "invalid polygon ranges";
        return false;
    }

    /*
     * Each worker owns the exact slots for its batch. A valid face of
     * degree n must contribute n-2 triangles, even in a padded buffer.
     */
    constexpr size_t kBatch    = Detail::FaceBatches::width_;
    const size_t     faceCount = counts.size(), batches = layout.Count();
    const size_t     cornerCount   = layout.Offset(batches);
    const size_t     triangleCount = cornerCount - 2 * faceCount;
    const bool       triangular    = cornerCount == 3 * faceCount;
    if (triangleCount > UINT32_MAX / 3) {
        error_ = "polygon soup exceeds the index range";
        return false;
    }
    const auto fail = [&] {
        indices_.clear();
        error_ = "invalid index, nonfinite point or degenerate polygon";
        return false;
    };
    auto directions = workspace_.Directions(triangleCount);
    indices_.resize(3 * triangleCount);
    std::vector<uint8_t> valid(batches, 1);
    Base::ParallelFor(batches, 1, [&](size_t batch) {
        const size_t begin = batch * kBatch, end = std::min(begin + kBatch, faceCount);
        size_t       start = layout.Offset(batch);
        const size_t first = start - 2 * begin;
        if (triangular && starts.empty()) {
            /*
             * The identity path preserves the orientation and the original float cross product.
             */
            for (size_t i = begin; i < end; ++i) {
                const auto a = corners[3 * i], b = corners[3 * i + 1], c = corners[3 * i + 2];
                if (a >= points.size() || b >= points.size() || c >= points.size()) {
                    valid[batch] = 0;
                    return;
                }
                auto       normal  = glm::cross(points[b] - points[a], points[c] - points[a]);
                const auto squared = glm::dot(normal, normal);
                if (!(squared > 1e-30f) || !std::isfinite(squared)) {
                    const auto precise = glm::cross(
                        glm::dvec3(points[b]) - glm::dvec3(points[a]),
                        glm::dvec3(points[c]) - glm::dvec3(points[a]));
                    const auto length = glm::length(precise);
                    if (length == 0 && mode == TriangulationMode::DIRECT) {
                        directions[i] = glm::vec3(0, 0, 1);
                        continue;
                    }
                    if (!(length > 0.0) || !std::isfinite(length)) {
                        valid[batch] = 0;
                        return;
                    }
                    normal = glm::vec3(precise / length);
                }
                directions[i] = normal * glm::inversesqrt(glm::dot(normal, normal));
            }
            std::copy_n(corners.data() + 3 * begin, 3 * (end - begin), indices_.data() + 3 * begin);
            return;
        }

        /*
         * A rejected polygon may not leave a hole or a partly triangulated batch.
         */
        Detail::FaceTriangles   triangulator;
        Detail::DirectTriangles direct;
        std::vector<uint32_t>   triangles;
        std::vector<glm::vec3>  normals;
        size_t                  target = first;
        for (size_t i = begin; i < end; ++i) {
            const auto loop = corners.subspan(starts.empty() ? start : starts[i], counts[i]);
            for (auto id : loop) {
                if (id >= points.size()) {
                    valid[batch] = 0;
                    return;
                }
            }
            start += counts[i];
            auto* destination = indices_.data() + target * 3;
            if (loop.size() == 4 &&
                EmitQuad(points, loop.data(), destination, directions[target])) {
                directions[target + 1] = directions[target];
                target += 2;
                continue;
            }

            /*
             * Only larger or nonconvex faces need scratch rings. Reuse their
             * capacity between faces, committing only complete triangulations.
             */
            triangles.clear();
            normals.clear();
            triangulator.Append(
                points, loop, triangles, normals, mode == TriangulationMode::CHECKED);
            if (normals.size() != loop.size() - 2 || triangles.size() != normals.size() * 3) {
                if (mode == TriangulationMode::CHECKED) {
                    valid[batch] = 0;
                    return;
                }

                /*
                 * Keep all corners of ambiguous faces. A collapsed triangle contributes
                 * a finite placeholder direction and retains its original three slots.
                 */
                for (auto id : loop) {
                    const auto& p = points[id];
                    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                        valid[batch] = 0;
                        return;
                    }
                }
                direct.Run(
                    uint32_t(loop.size()),
                    [&](uint32_t j) { return points[loop[j]]; },
                    [&](uint32_t a, uint32_t b, uint32_t c) {
                        *destination++ = loop[a];
                        *destination++ = loop[b];
                        *destination++ = loop[c];
                        const glm::dvec3 origin(points[loop[a]]);
                        const auto       normal = glm::cross(
                            glm::dvec3(points[loop[b]]) - origin,
                            glm::dvec3(points[loop[c]]) - origin);
                        const double length = glm::length(normal);
                        directions[target++] =
                            length > 0 ? glm::vec3(normal / length) : glm::vec3(0, 0, 1);
                    });
                continue;
            }
            std::copy(triangles.begin(), triangles.end(), destination);
            const auto direction = normals.front();
            std::fill_n(
                directions.begin() + target,
                normals.size(),
                direction * glm::inversesqrt(glm::dot(direction, direction)));
            target += normals.size();
        }
    });
    if (std::find(valid.begin(), valid.end(), 0) != valid.end()) {
        return fail();
    }
    workspace_.Build(
        points,
        indices_,
        enableHardEdge,
        hardEdgeAngleDegrees,
        vertices_,
        vertices_normal_,
        source_vertex_indices_);
    soup_ = std::move(soup);
    return true;
}

/**
 * @brief Discards the current contents.
 */
void SoupTess::Clear() {
    ResetOutput();
    workspace_ = {};
}

/**
 * @brief Invalidates all observable results before validating another input.
 */
void SoupTess::ResetOutput() {
    soup_.reset();
    vertices_.clear();
    vertices_normal_.clear();
    indices_.clear();
    source_vertex_indices_.clear();
    error_.clear();
}

/**
 * @brief Checks whether the soup tess contains no elements.
 * @return True when the active range is empty.
 */
bool SoupTess::Empty() const {
    return indices_.empty();
}

/**
 * @brief Provides the vertices in storage or incident order.
 * @return Vertices.
 */
std::span<const glm::vec3> SoupTess::Vertices() const {
    if (vertices_.empty() && soup_) {
        return soup_->Vertices().View();
    }

    return std::span<const glm::vec3>(vertices_.data(), vertices_.size());
}

/**
 * @brief Retrieves the vertices normal of the soup tess.
 * @return Vertices normal.
 */
std::span<const glm::vec3> SoupTess::VerticesNormal() const {
    return std::span<const glm::vec3>(vertices_normal_.data(), vertices_normal_.size());
}

/**
 * @brief Retrieves the indices of the soup tess.
 * @return Indices.
 */
std::span<const uint32_t> SoupTess::Indices() const {
    return std::span<const uint32_t>(indices_.data(), indices_.size());
}

/**
 * @brief Retrieves the source vertex indices of the soup tess.
 * @return Source vertex indices.
 */
std::span<const uint32_t> SoupTess::SourceVertexIndices() const {
    return std::span<const uint32_t>(source_vertex_indices_.data(), source_vertex_indices_.size());
}

/**
 * @brief Retrieves the error of the soup tess.
 * @return Error.
 */
std::string SoupTess::Error() const {
    return error_;
}

}
