/**
 * @file direct-triangulation.cc
 * @brief Streams complete triangle ranges and optional UVs directly into their final slots.
 */

#include "triangulator.h"

#include "base/parallel/parallel.h"
#include "soup/face-batches.h"
#include "soup/soup.h"
#include "tessellation/direct-triangles.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>

#include <glm/vec4.hpp>

namespace XOS::TS {

namespace {

/**
 * @brief Transposes four independent quads for lane-wise cross products.
 * @param points Validated source positions.
 * @param ids Four consecutive groups of four indices.
 * @return One AC flag per quad. Exceptional scales and folds use the scalar policy.
 */
glm::bvec4 Diagonals(std::span<const glm::vec3> points, const uint32_t* ids) noexcept {
    using Block     = std::array<glm::vec4, 3>;
    const auto read = [&](size_t i) {
        const auto& a = points[ids[i]];
        const auto& b = points[ids[i + 4]];
        const auto& c = points[ids[i + 8]];
        const auto& d = points[ids[i + 12]];
        return Block{
            glm::vec4(a.x, b.x, c.x, d.x),
            glm::vec4(a.y, b.y, c.y, d.y),
            glm::vec4(a.z, b.z, c.z, d.z)};
    };
    const auto edge = [](const Block& a, const Block& b) {
        return Block{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    };

    /*
     * Match the scalar cross product expression within each lane. Splitting
     * multiply and subtract across temporaries changes near-tied diagonals on
     * processors that contract the scalar expression to a single instruction.
     */
    const auto cross = [](const Block& a, const Block& b) {
        Block result;
        for (int i = 0; i < 4; ++i) {
            result[0][i] = a[1][i] * b[2][i] - b[1][i] * a[2][i];
            result[1][i] = a[2][i] * b[0][i] - b[2][i] * a[0][i];
            result[2][i] = a[0][i] * b[1][i] - b[0][i] * a[1][i];
        }
        return result;
    };
    const auto dot = [](const Block& a, const Block& b) {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    };

    /*
     * Both diagonal choices agree on orientation for ordinary convex quads.
     * Leave ambiguous directions and extreme scales to the single-face path.
     */
    const auto a = read(0), b = read(1), c = read(2), d = read(3);
    const auto ab = edge(a, b), ac = edge(a, c), ad = edge(a, d);
    const auto abc = cross(ab, ac), acd = cross(ac, ad);
    const auto abd = cross(ab, ad), bcd = cross(edge(b, c), edge(b, d));
    const auto left      = dot(abc, abc) + dot(acd, acd);
    const auto right     = dot(abd, abd) + dot(bcd, bcd);
    const auto coherence = glm::min(dot(abc, acd), dot(abd, bcd));
    glm::bvec4 result    = glm::lessThanEqual(left, right);
    for (int i = 0; i < 4; ++i) {
        if (!(coherence[i] > 0) || !std::isfinite(left[i] + right[i])) {
            const auto* face = ids + 4 * i;
            result[i]        = Detail::DirectDiagonal(
                points[face[0]], points[face[1]], points[face[2]], points[face[3]]);
        }
    }
    return result;
}

/**
 * @brief Tests packed point words without evaluating any edge or face predicates.
 * @param points Disjoint contiguous range of control positions.
 * @return False if any component contains infinity or NaN.
 */
bool Finite(std::span<const Span::Vec3F32> points) noexcept {
    uint32_t largest = 0;
    for (const auto& p : points) {
        for (int i = 0; i < 3; ++i) {
            largest = std::max(largest, std::bit_cast<uint32_t>(p[i]) & 0x7fffffffu);
        }
    }
    return largest < 0x7f800000u;
}

}

/**
 * @brief Writes n-2 triples without rejecting crossings, repeated indices or zero-area faces.
 * @param soup Source retained until all workers have joined.
 * @param container Cleared destination with reusable capacity.
 * @param multithreading Allow the shared worker pool when enabled at compile time.
 * @return True after committing complete index, face range and optional UV arrays.
 */
bool SoupTriangulator::Direct(
    const Soup&                    soup,
    SoupTrianglesIndicesContainer& container,
    bool                           multithreading) {
    const auto          points  = soup.Vertices().View();
    const auto          indices = soup.FacesIndices().View();
    const auto          starts  = soup.FacesVerticesStart().View();
    const auto          sizes   = soup.FacesVerticesCount().View();
    Detail::FaceBatches layout;
    if (points.size() > UINT32_MAX || !layout.Build(sizes, starts, indices.size())) {
        return false;
    }
    const size_t batches = layout.Count(), total = layout.Offset(batches);
    const size_t triangles = total - 2 * sizes.size();
    if (triangles > UINT32_MAX / 3) {
        return false;
    }

    /*
     * Padding belongs to the storage layout, never to a UV island. Both packed
     * and identically padded per-corner charts are accepted.
     */
    const auto corners  = soup.FacesVerticesUv().View();
    const auto vertices = soup.VerticesUv().View();
    const bool chart = !corners.empty(), textured = chart || !vertices.empty();
    if ((chart && corners.size() != total && corners.size() != indices.size()) ||
        (!chart && textured && vertices.size() != points.size())) {
        return false;
    }

    container.indices_.Reserve(3 * triangles);
    container.face_indices_start_.Reserve(sizes.size());
    container.face_indices_count_.Reserve(sizes.size());
    if (textured) {
        container.triangle_uv_.Reserve(3 * triangles);
    }
    auto* output = container.indices_.Data();
    auto* begin  = container.face_indices_start_.Data();
    auto* count  = container.face_indices_count_.Data();
    auto* uv     = container.triangle_uv_.Data();

    /*
     * Every batch has complete write ownership. The single range reduction
     * before indexed access allows vectorized copies for homogeneous inputs.
     */
    const auto batch = [&](size_t slot) {
        constexpr size_t kWidth = Detail::FaceBatches::width_;
        const size_t     first = slot * kWidth, end = std::min(first + kWidth, sizes.size());
        const auto       firstPoint = points.size() * slot / batches;
        const auto       lastPoint  = points.size() * (slot + 1) / batches;
        if (!Finite(points.subspan(firstPoint, lastPoint - firstPoint))) {
            return false;
        }

        size_t offset = layout.Offset(slot);
        size_t target = 3 * (offset - 2 * first);
        if (starts.empty() || layout.Stride()) {
            const auto limit   = layout.Offset(slot + 1);
            uint32_t   largest = 0;
            for (size_t i = offset; i < limit; ++i) {
                largest = std::max(largest, indices[i]);
            }
            if (largest >= points.size()) {
                return false;
            }
        }
        if (layout.Stride() == 3) {
            for (size_t i = first; i < end; ++i) {
                begin[i] = uint32_t(3 * i);
            }
            std::fill(count + first, count + end, 3);
            std::copy_n(indices.data() + offset, 3 * (end - first), output + target);
            if (chart) {
                std::copy_n(corners.data() + offset, 3 * (end - first), uv + target);
            } else if (textured) {
                for (size_t i = target; i < 3 * end; ++i) {
                    uv[i] = vertices[indices[i]];
                }
            }
            return true;
        }
        if (layout.Stride() == 4) {
            std::fill(count + first, count + end, 6);
            const auto writeBlock = [&]<bool withUV>() {
                const auto emit = [&](size_t i, bool ac) {
                    const auto* ids   = indices.data() + 4 * i;
                    const auto  write = [&](const auto* source, auto* destination) {
                        destination[0] = source[0];
                        destination[1] = source[1];
                        destination[2] = source[ac ? 2 : 3];
                        destination[3] = source[ac ? 0 : 1];
                        destination[4] = source[2];
                        destination[5] = source[3];
                    };
                    begin[i] = uint32_t(6 * i);
                    write(ids, output + 6 * i);
                    if constexpr (withUV) {
                        if (chart) {
                            write(corners.data() + 4 * i, uv + 6 * i);
                        } else {
                            const glm::vec2 samples[]{
                                vertices[ids[0]],
                                vertices[ids[1]],
                                vertices[ids[2]],
                                vertices[ids[3]]};
                            write(samples, uv + 6 * i);
                        }
                    }
                };

                /*
                 * Four independent faces share the arithmetic but retain their own
                 * original corner identities. The tail reads only full polygons.
                 */
                size_t i = first;
                for (; i + 4 <= end; i += 4) {
                    const auto ac = Diagonals(points, indices.data() + 4 * i);
                    for (int lane = 0; lane < 4; ++lane) {
                        emit(i + lane, ac[lane]);
                    }
                }
                for (; i < end; ++i) {
                    const auto* ids = indices.data() + 4 * i;
                    emit(
                        i,
                        Detail::DirectDiagonal(
                            points[ids[0]], points[ids[1]], points[ids[2]], points[ids[3]]));
                }
            };

            /*
             * Select the output streams once per batch so geometry-only work
             * contains no chart branches or temporary texture samples.
             */
            if (textured) {
                writeBlock.template operator()<true>();
            } else {
                writeBlock.template operator()<false>();
            }
            return true;
        }

        /*
         * Texture lookup uses the original corner, including when two corners
         * of a collapsed face reference the same position with different UVs.
         */
        Detail::DirectTriangles split;
        for (size_t f = first; f < end; ++f) {
            const auto source = starts.empty() ? offset : starts[f];
            const auto loop   = indices.subspan(source, sizes[f]);
            if (!starts.empty() && *std::max_element(loop.begin(), loop.end()) >= points.size()) {
                return false;
            }
            begin[f]         = uint32_t(target);
            count[f]         = 3 * (sizes[f] - 2);
            const auto base  = corners.size() == total ? offset : source;
            const auto write = [&](uint32_t slotIndex) {
                const auto vertex = loop[slotIndex];
                output[target]    = vertex;
                if (textured) {
                    uv[target] = chart ? corners[base + slotIndex] : vertices[vertex];
                }
                ++target;
            };
            split.Run(
                sizes[f],
                [&](uint32_t i) { return points[loop[i]]; },
                [&](uint32_t a, uint32_t b, uint32_t c) {
                    write(a);
                    write(b);
                    write(c);
                });
            offset += sizes[f];
        }
        return true;
    };

    if (multithreading && sizes.size() >= 4096) {
        std::atomic<bool> failed(false);
        Base::ParallelFor(batches, 1, [&](size_t i) {
            if (!batch(i)) {
                failed.store(true, std::memory_order_relaxed);
            }
        });
        if (failed.load(std::memory_order_relaxed)) {
            return false;
        }
    } else {
        for (size_t i = 0; i < batches; ++i) {
            if (!batch(i)) {
                return false;
            }
        }
    }
    container.indices_.CommitWritten(3 * triangles);
    container.face_indices_start_.CommitWritten(sizes.size());
    container.face_indices_count_.CommitWritten(sizes.size());
    if (textured) {
        container.triangle_uv_.CommitWritten(3 * triangles);
    }
    return true;
}

}
