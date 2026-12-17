/**
 * @file intersections.cc
 * @brief Screens triangulated surface faces for contact outside their shared topology.
 */

#include "intersections.h"

#include "contact-query.h"

#include "base/math/spatial/aabb/box-tree.h"
#include "base/parallel/parallel.h"
#include "tessellation/ear-clipper.h"
#include "tessellation/quad-split.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <vector>

namespace XOS::TS::Surface {

namespace {

using XOS::TS::Detail::Bounds;
using XOS::TS::Detail::BoxTree;
using Positions = std::array<glm::dvec3, 3>;

using Triangle = Detail::ContactTriangle;

/**
 * @brief Loads one coordinate without narrowing double-precision meshes.
 * @param mesh Valid mesh owning the point.
 * @param v Live vertex handle.
 * @return Double precision position.
 */
glm::dvec3 Position(const Mesh& mesh, Vertex v) {
    const auto& p = mesh.GetPosition(v);
    return {p[0], p[1], p[2]};
}

/**
 * @brief Records the same quad diagonal as the modeling tessellator and projects larger faces.
 * @param mesh Mesh with verified face cycles.
 * @param triangles Receives original vertex handles and the edges belonging to the mesh.
 * @param boxes Receives a tight box per nondegenerate triangle in the same order.
 * @param verified True only for previously validated face cycles.
 * @param unresolved Optional output for unusable faces. Null stops at the first failure.
 * @return False when a complete tessellation is required but unavailable.
 */
bool Triangulate(
    const Mesh&            mesh,
    std::vector<Triangle>& triangles,
    std::vector<Bounds>&   boxes,
    bool                   verified,
    std::vector<Face>*     unresolved) {
    using Vec = glm::vec<3, Scalar>;
    XOS::TS::Detail::EarClipper clipper;
    std::vector<Vertex>         ring;
    std::vector<glm::dvec2>     projected;
    std::vector<Halfedge>       sides;
    const auto count = verified ? mesh.HalfedgesCount() - 2 * mesh.FacesCount() : mesh.FacesCount();
    triangles.reserve(count);
    boxes.reserve(count);

    const auto process = [&](Face face) {
        ring.clear();
        if (verified) {
            for (auto side : mesh.Halfedges(face)) {
                ring.push_back(mesh.ToVertex(side));
            }
        } else {
            if (!Detail::ReadRing(mesh, face, sides) || sides.size() < 3) {
                return false;
            }
            for (auto side : sides) {
                const auto vertex = mesh.ToVertex(side);
                const auto point  = Position(mesh, vertex);
                if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
                    return false;
                }
                ring.push_back(vertex);
            }
        }

        /*
         * A triangulation diagonal may only be shared inside the originating
         * face. Two different faces may meet along original boundary edges.
         */
        const auto adjacent = [&](size_t a, size_t b) {
            return (a + 1) % ring.size() == b || (b + 1) % ring.size() == a;
        };
        const auto append = [&](size_t a, size_t b, size_t c) {
            const auto p = Position(mesh, ring[a]), q = Position(mesh, ring[b]);
            const auto r       = Position(mesh, ring[c]);
            const auto normal  = glm::cross(q - p, r - p);
            const auto squared = glm::dot(normal, normal);
            if (!(squared > 0) || !std::isfinite(squared)) {
                return false;
            }
            const unsigned edges = adjacent(b, c) | (adjacent(c, a) << 1) | (adjacent(a, b) << 2);
            triangles.push_back({
                {ring[a], ring[b], ring[c]},
                face, edges
            });
            auto& box = boxes.emplace_back();
            box.Extend(p);
            box.Extend(q);
            box.Extend(r);
            return true;
        };
        if (ring.size() == 3) {
            if (!append(0, 1, 2)) {
                return false;
            }
            return true;
        }
        if (ring.size() == 4) {
            constexpr uint32_t kLoop[] = {0, 1, 2, 3};
            uint32_t           indices[6];
            const auto         emitted = XOS::TS::Detail::SplitQuad(
                Vec(Position(mesh, ring[0])),
                Vec(Position(mesh, ring[1])),
                Vec(Position(mesh, ring[2])),
                Vec(Position(mesh, ring[3])),
                kLoop,
                indices);
            return emitted == 6 && append(indices[0], indices[1], indices[2]) &&
                   append(indices[3], indices[4], indices[5]);
        }

        /*
         * Work relative to a local origin so the dropped coordinate is selected
         * by the shape of the contour rather than its distance from the origin.
         */
        const auto origin = Position(mesh, ring.front());
        glm::dvec3 area(0), last(0);
        for (auto vertex : ring) {
            const auto delta = Position(mesh, vertex) - origin;
            area += glm::cross(last, delta);
            last = delta;
        }
        area           = glm::abs(area);
        const int drop = area.x >= area.y && area.x >= area.z ? 0 : area.y >= area.z ? 1 : 2;
        projected.clear();
        for (auto vertex : ring) {
            const auto point = Position(mesh, vertex) - origin;
            projected.emplace_back(point[(drop + 1) % 3], point[(drop + 2) % 3]);
        }
        const auto indices = clipper.Clip(projected);
        if (indices.size() != 3 * (ring.size() - 2)) {
            return false;
        }
        for (size_t i = 0; i < indices.size(); i += 3) {
            if (!append(indices[i], indices[i + 1], indices[i + 2])) {
                return false;
            }
        }
        return true;
    };

    for (auto face : mesh.Faces()) {
        const auto start = triangles.size();
        if (!process(face)) {
            if (!unresolved) {
                return false;
            }
            /*
             * A partial polygon must not produce phantom contacts or conceal
             * valid contacts between other components of the same input.
             */
            triangles.resize(start);
            boxes.resize(start);
            unresolved->push_back(face);
        }
    }
    return true;
}

/**
 * @brief Tests a separating axis on two triangles or one triangle and a collapsed segment.
 * @param a First set of corners relative to the common origin.
 * @param b Second set of corners in the same frame.
 * @param axis Candidate axis, which can vanish for parallel edges.
 * @param extent Per-coordinate upper bound on point magnitudes.
 * @return True only for a gap larger than the projection rounding allowance.
 */
bool Separated(
    const Positions&  a,
    const Positions&  b,
    const glm::dvec3& axis,
    const glm::dvec3& extent) {
    constexpr double kTolerance = 32 * std::numeric_limits<double>::epsilon();
    const double     error      = kTolerance * glm::dot(glm::abs(axis), extent);
    const double     p = glm::dot(a[0], axis), q = glm::dot(a[1], axis), r = glm::dot(a[2], axis);
    const double     x = glm::dot(b[0], axis), y = glm::dot(b[1], axis), z = glm::dot(b[2], axis);
    return std::max({p, q, r}) + error < std::min({x, y, z}) ||
           std::max({x, y, z}) + error < std::min({p, q, r});
}

/**
 * @brief Applies the separating axis test including in-plane axes for coplanar input.
 * @param a First triangle or segment represented by two equal corners.
 * @param b Second triangle or segment, with at least one full triangle in the pair.
 * @param extent Bounds on absolute coordinate values in the common frame.
 * @return True for a crossing, overlap or touch.
 */
bool Overlaps(const Positions& a, const Positions& b, const glm::dvec3& extent) {
    const Positions u{a[1] - a[0], a[2] - a[1], a[0] - a[2]};
    const Positions v{b[1] - b[0], b[2] - b[1], b[0] - b[2]};
    const auto      n = glm::cross(u[0], u[1]), m = glm::cross(v[0], v[1]);
    if (Separated(a, b, n, extent) || Separated(a, b, m, extent)) {
        return false;
    }
    for (size_t i = 0; i < 3; ++i) {
        /*
         * The cross products of coplanar edges are all normal to their plane.
         * Include perpendiculars within the plane to separate disjoint intervals.
         */
        if (Separated(a, b, glm::cross(n, u[i]), extent) ||
            Separated(a, b, glm::cross(m, v[i]), extent)) {
            return false;
        }
        for (const auto& edge : v) {
            if (Separated(a, b, glm::cross(u[i], edge), extent)) {
                return false;
            }
        }
    }
    return !Separated(a, b, glm::cross(m, u[0]), extent) &&
           !Separated(a, b, glm::cross(n, v[0]), extent);
}

/**
 * @brief Distinguishes intended shared features from penetration and coincident geometry.
 * @param mesh Validated source of vertex positions.
 * @param first Triangle from the candidate surface.
 * @param second Distinct triangle whose bounds overlap the first.
 * @return True when the pair meets outside its shared vertices or its common edge.
 */
bool InvalidContact(const Mesh& mesh, const Triangle& first, const Triangle& second) {
    const auto& left   = first.vertices_;
    const auto& right  = second.vertices_;
    unsigned    shared = 0, commonA = 0, commonB = 0, otherA = 3, otherB = 3;
    for (unsigned i = 0; i < 3; ++i) {
        for (unsigned j = 0; j < 3; ++j) {
            if (left[i] == right[j]) {
                ++shared;
                commonA = i;
                commonB = j;
                otherA -= i;
                otherB -= j;
            }
        }
    }
    if (shared == 3) {
        return true;
    }
    const auto origin = Position(mesh, left[commonA]);
    if (shared == 2) {
        /*
         * Noncoplanar faces meeting along the same edge share only that edge.
         * Coplanar faces must lie in opposite half planes of the shared line.
         */
        if (first.owner_ != second.owner_ &&
            (!(first.edges_ & (1u << otherA)) || !(second.edges_ & (1u << otherB)))) {
            return true;
        }
        const auto edge   = Position(mesh, left[3 - commonA - otherA]) - origin;
        const auto p      = Position(mesh, left[otherA]) - origin;
        const auto q      = Position(mesh, right[otherB]) - origin;
        const auto normal = glm::cross(edge, p);
        if (glm::dot(normal, glm::cross(edge, q)) <= 0) {
            return false;
        }
        constexpr double kTolerance = 32 * std::numeric_limits<double>::epsilon();
        const auto       bound      = glm::dot(glm::abs(normal), glm::abs(q));
        return std::abs(glm::dot(normal, q)) <= kTolerance * bound;
    }

    Positions  a, b;
    glm::dvec3 extent(0);
    for (unsigned i = 0; i < 3; ++i) {
        a[i]   = Position(mesh, left[i]) - origin;
        b[i]   = Position(mesh, right[i]) - origin;
        extent = glm::max(extent, glm::max(glm::abs(a[i]), glm::abs(b[i])));
    }
    if (!shared) {
        return Overlaps(a, b, extent);
    }

    /*
     * A separating plane through the shared point certifies that the two
     * opposite edges are strictly on different sides. Adjacent fans often
     * satisfy this cheap test. Ambiguous pairs still need both segment tests.
     */
    const auto& p    = a[(commonA + 1) % 3];
    const auto& q    = a[(commonA + 2) % 3];
    const auto& r    = b[(commonB + 1) % 3];
    const auto& s    = b[(commonB + 2) % 3];
    const auto  axis = (p + q) - (r + s);
    const auto  tolerance =
        32 * std::numeric_limits<double>::epsilon() * glm::dot(glm::abs(axis), extent);
    if (glm::dot(p, axis) > tolerance && glm::dot(q, axis) > tolerance &&
        glm::dot(r, axis) < -tolerance && glm::dot(s, axis) < -tolerance) {
        return false;
    }

    /*
     * For two convex triangles meeting at a single vertex, any additional
     * common ray reaches at least one opposite edge. Test those two segments
     * instead of masking the entire pair or shrinking the triangles.
     */
    const auto opposite = [](const Positions& points, unsigned index) {
        const auto& from = points[(index + 1) % 3];
        return Positions{from, points[(index + 2) % 3], from};
    };
    return Overlaps(opposite(a, commonA), b, extent) || Overlaps(a, opposite(b, commonB), extent);
}

}

/**
 * @brief Shares verified triangle geometry with the shell repair stage.
 * @param mesh Topologically verified surface.
 * @param triangles Output triangle references.
 * @param boxes Output triangle bounds.
 * @return True for a complete triangulation.
 */
bool Detail::ContactGeometry(
    const Mesh&                           mesh,
    std::vector<ContactTriangle>&         triangles,
    std::vector<XOS::TS::Detail::Bounds>& boxes) {
    return Triangulate(mesh, triangles, boxes, true, nullptr);
}

/**
 * @brief Shares one broad phase between first-hit checks and complete face selection queries.
 * @param mesh Read-only surface under inspection.
 * @param verified True for a previously inspected halfedge complex.
 * @param pairs Optional destination for all detected face pairs. Null stops on the first hit.
 * @param unresolved Optional destination for faces omitted from tessellation.
 * @return True only if every polygon was processed without an illegal contact.
 */
bool Detail::ScanContacts(
    const Mesh&            mesh,
    bool                   verified,
    std::vector<FacePair>* pairs,
    std::vector<Face>*     unresolved) {
    std::vector<Triangle> triangles;
    std::vector<Bounds>   boxes;
    if (!Triangulate(mesh, triangles, boxes, verified, unresolved) ||
        triangles.size() > std::numeric_limits<uint32_t>::max() / 2) {
        return false;
    }

    BoxTree tree;
    tree.BuildForOverlap(boxes);
    std::atomic<bool>                  valid{true};
    constexpr size_t                   kBatch  = 256;
    const auto                         batches = (triangles.size() + kBatch - 1) / kBatch;
    std::vector<std::vector<FacePair>> results(pairs ? batches : 0);
    Base::ParallelFor(batches, 4, [&](size_t batch) {
        const size_t end = std::min((batch + 1) * kBatch, triangles.size());
        for (size_t i = batch * kBatch; i < end && valid.load(std::memory_order_relaxed); ++i) {
            tree.Overlap(boxes[i], 0, [&](uint32_t j) {
                if (j <= i || !boxes[i].Overlaps(boxes[j]) ||
                    !InvalidContact(mesh, triangles[i], triangles[j])) {
                    return;
                }
                if (!pairs) {
                    valid.store(false, std::memory_order_relaxed);
                    return;
                }
                const auto a = triangles[i].owner_, b = triangles[j].owner_;
                results[batch].push_back({std::min(a, b), std::max(a, b)});
            });
        }
    });
    if (pairs) {
        /*
         * Merge in batch order. Several triangles can represent the same
         * polygon pair and must produce only one public entry.
         */
        for (const auto& batch : results) {
            pairs->insert(pairs->end(), batch.begin(), batch.end());
        }
        std::sort(pairs->begin(), pairs->end());
        pairs->erase(std::unique(pairs->begin(), pairs->end()), pairs->end());
    }
    return valid.load(std::memory_order_relaxed) && (!pairs || pairs->empty()) &&
           (!unresolved || unresolved->empty());
}

/**
 * @brief Validates topology before any unbounded traversal and checks each candidate pair once.
 * @param mesh Read-only version to inspect.
 * @param requireClosed Reject empty results and open rims when set.
 * @return False for malformed geometry, incomplete tessellation or an illegal contact.
 */
bool IsManifoldWithoutIntersections(const Mesh& mesh, bool requireClosed) {
    return mesh.IsManifoldSurface(requireClosed) &&
           Detail::ScanContacts(mesh, true, nullptr, nullptr);
}

}
