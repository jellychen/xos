/**
 * @file triangulator.cc
 * @brief Writes verified modeling triangles and source face ranges into reserved storage.
 */

#include "triangulator.h"

#include "face-triangles.h"
#include "soup/face-batches.h"
#include "soup/soup.h"
#include "base/parallel/parallel.h"
#include "tessellation/quad-split.h"
#include "tessellation/tess-polygon-3d.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace XOS::TS {

namespace {

/**
 * @brief Checks triangle geometry after index validation, including extreme scales.
 * @param a First triangle point.
 * @param b Second triangle point.
 * @param c Third triangle point.
 * @return False for a collapsed or nonfinite triangle.
 */
bool ValidTriangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) noexcept {
    const auto area   = glm::cross(glm::dvec3(b) - glm::dvec3(a), glm::dvec3(c) - glm::dvec3(a));
    const auto square = glm::dot(area, area);
    return square > 0 && std::isfinite(square);
}

}

/**
 * @brief Copies one completely validated triangle stream to an owning indexed mesh.
 * @param soup Source mesh, borrowed without changing its optional offset cache.
 * @param multithreading Allow worker batches when enabled at compile time.
 * @param mode Triangle emission policy.
 * @return Owned mesh, or null if any input polygon failed.
 */
std::shared_ptr<Math::Mesh3D>
SoupTriangulator::ToMesh3D(Soup* soup, bool multithreading, TriangulationMode mode) {
    SoupTrianglesIndicesContainer triangles;
    if (!Perform(soup, &triangles, multithreading, mode)) {
        return nullptr;
    }
    const auto  points  = soup->Vertices().View();
    const auto& indices = triangles.Indices();
    auto        mesh    = std::make_shared<Math::Mesh3D>();
    mesh->vertices_.assign(points.begin(), points.end());
    mesh->indices_.assign(indices.Data(), indices.Data() + indices.Count());
    return mesh;
}

/**
 * @brief Retains the existing mutable soup entry point without modifying the source.
 * @param soup Borrowed source geometry.
 * @param container Output indices.
 * @param multithreading Allow independent partitions in threaded builds.
 * @param mode Triangle emission policy.
 * @return True on complete triangulation.
 */
bool SoupTriangulator::Perform(
    Soup*                          soup,
    SoupTrianglesIndicesContainer* container,
    bool                           multithreading,
    TriangulationMode              mode) {
    return PerformReadOnly(soup, container, multithreading, mode);
}

/**
 * @brief Partitions faces by logical corner prefixes, committing only complete output.
 * @param soup Source polygon soup, borrowed for the duration of this call.
 * @param container Receives indices and per-face ranges, empty after failure.
 * @param multithreading Request parallel batches when the build permits them.
 * @param mode Direct writes all addressable polygons. Checked validates the geometry.
 * @return True if each input face contributed exactly its degree minus two triangles.
 */
bool SoupTriangulator::PerformReadOnly(
    const Soup*                    soup,
    SoupTrianglesIndicesContainer* container,
    bool                           multithreading,
    TriangulationMode              mode) {
    if (!container) {
        return false;
    }
    container->Clear();
    if (!soup || soup->Empty()) {
        return false;
    }
    if (mode == TriangulationMode::DIRECT) {
        return Direct(*soup, *container, multithreading);
    }

    const auto          points  = soup->Vertices().View();
    const auto          corners = soup->FacesIndices().View();
    const auto          starts  = soup->FacesVerticesStart().View();
    const auto          sizes   = soup->FacesVerticesCount().View();
    Detail::FaceBatches layout;
    if (points.size() > UINT32_MAX || !layout.Build(sizes, starts, corners.size())) {
        return false;
    }
    const auto triangles = layout.Offset(layout.Count()) - 2 * sizes.size();
    if (triangles > UINT32_MAX / 3) {
        return false;
    }

    /*
     * The reserved arrays have zero logical length until every worker joins.
     * No task-local index vector, prefix merge or source mutation is necessary.
     */
    container->indices_.Reserve(3 * triangles);
    container->face_indices_start_.Reserve(sizes.size());
    container->face_indices_count_.Reserve(sizes.size());
    auto*             output = container->indices_.Data();
    auto*             begin  = container->face_indices_start_.Data();
    auto*             count  = container->face_indices_count_.Data();
    std::atomic<bool> failed(false);
    const auto        batch = [&](size_t slot) {
        constexpr size_t kWidth = Detail::FaceBatches::width_;
        const size_t     first = slot * kWidth, end = std::min(first + kWidth, sizes.size());
        size_t           offset = layout.Offset(slot);
        size_t           target = 3 * (offset - 2 * first);
        /*
         * Validate packed blocks before any indirect read. Separate uniform
         * degrees keep both range writes sequential and remove the per-face dispatch.
         */
        if (layout.Stride() == 3 || layout.Stride() == 4) {
            const auto stride  = layout.Stride();
            uint32_t   largest = 0;
            for (size_t i = stride * first; i < stride * end; ++i) {
                largest = std::max(largest, corners[i]);
            }
            if (largest >= points.size()) {
                return false;
            }
            if (stride == 3) {
                for (size_t i = first; i < end; ++i) {
                    const auto* ids = corners.data() + 3 * i;
                    if (!ValidTriangle(points[ids[0]], points[ids[1]], points[ids[2]])) {
                        return false;
                    }
                    begin[i] = static_cast<uint32_t>(3 * i);
                }
                std::fill(count + first, count + end, 3);
                std::copy_n(corners.data() + 3 * first, 3 * (end - first), output + 3 * first);
                return true;
            }
            std::fill(count + first, count + end, 6);
            for (size_t i = first; i < end; ++i) {
                const auto* ids     = corners.data() + 4 * i;
                const int   emitted = Detail::SplitQuad(
                    points[ids[0]],
                    points[ids[1]],
                    points[ids[2]],
                    points[ids[3]],
                    ids,
                    output + 6 * i);
                if (emitted != 6) {
                    return false;
                }
                begin[i] = static_cast<uint32_t>(6 * i);
                if (i + 1 == end) {
                    return true;
                }
            }
        }

        Detail::FaceTriangles                validator;
        TessPolygon3D                        clipper(glm::value_ptr(points.front()));
        std::vector<std::array<unsigned, 3>> clipped;
        for (size_t face = first; face < end; ++face) {
            const auto loop = corners.subspan(starts.empty() ? offset : starts[face], sizes[face]);
            const auto written = 3 * (loop.size() - 2);
            auto*      result  = output + target;
            begin[face]        = static_cast<uint32_t>(target);
            count[face]        = static_cast<uint32_t>(written);
            offset += loop.size();
            target += written;
            for (const auto id : loop) {
                if (id >= points.size()) {
                    return false;
                }
            }

            /*
             * Common degrees write directly to their final slots. Retain the
             * modeling diagonal policy, independently of rendering fan order.
             */
            if (loop.size() == 3) {
                if (!ValidTriangle(points[loop[0]], points[loop[1]], points[loop[2]])) {
                    return false;
                }
                std::copy_n(loop.data(), 3, result);
                continue;
            }
            if (loop.size() == 4) {
                const auto emitted = Detail::SplitQuad(
                    points[loop[0]],
                    points[loop[1]],
                    points[loop[2]],
                    points[loop[3]],
                    loop.data(),
                    result);
                if (emitted != 6) {
                    return false;
                }
                continue;
            }

            /*
             * The general clipper emits counterclockwise projected triangles.
             * Restore the source winding before a halfedge consumer builds twins.
             */
            if (!validator.Prepare(points, loop)) {
                return false;
            }
            clipper.Subdivision(loop.data(), loop.size(), clipped, TriangulationMode::CHECKED);
            if (clipped.size() != loop.size() - 2) {
                return false;
            }
            validator.Stabilize(points, clipped);
            const bool flip = validator.Clockwise();
            for (const auto& tri : clipped) {
                *result++ = tri[0];
                *result++ = tri[flip ? 2 : 1];
                *result++ = tri[flip ? 1 : 2];
            }
        }
        return true;
    };

    if (multithreading && sizes.size() >= 4096) {
        Base::ParallelFor(layout.Count(), 1, [&](size_t slot) {
            if (!batch(slot)) {
                failed.store(true, std::memory_order_relaxed);
            }
        });
        if (failed.load(std::memory_order_relaxed)) {
            return false;
        }
    } else {
        for (size_t slot = 0; slot < layout.Count(); ++slot) {
            if (!batch(slot)) {
                return false;
            }
        }
    }
    container->indices_.CommitWritten(3 * triangles);
    container->face_indices_start_.CommitWritten(sizes.size());
    container->face_indices_count_.CommitWritten(sizes.size());
    return true;
}

}
