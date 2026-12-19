/**
 * @file intersections.cc
 * @brief Screens triangulated surface faces for contact outside their shared topology.
 */

#include "intersections.h"

#include "contact-index.h"
#include "surface/inspector-troubleshoot.h"

#include "base/math/spatial/aabb/box-tree.h"
#include "base/math/spatial/triangle-contact.h"
#include "base/parallel/parallel.h"
#include "tessellation/ear-clipper.h"
#include "tessellation/quad-split.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <span>
#include <type_traits>
#include <vector>

namespace XOS::TS::Surface {

namespace {

using XOS::TS::Detail::Bounds;
using XOS::TS::Detail::BoxTree;

using Triangle = Detail::ContactTriangle;

/**
 * @brief Loads one coordinate without narrowing double-precision meshes.
 * @param mesh Valid mesh owning the point.
 * @param v Live vertex handle.
 * @return Double precision position.
 */
glm::dvec3 Position(const auto& mesh, Vertex v) {
    const auto& p = mesh.GetPosition(v);
    return {p[0], p[1], p[2]};
}

/**
 * @brief Records one contact primitive with its original polygon edges.
 * @param mesh Source with finite vertex positions.
 * @param face Owner of the primitive.
 * @param ring Original perimeter in traversal order.
 * @param a First corner index.
 * @param b Second corner index.
 * @param c Third corner index.
 * @param triangle Destination for connectivity and edge flags.
 * @param box Destination for the tight bounds.
 * @return False for a collapsed or unrepresentable triangle.
 */
bool WriteContact(
    const auto& mesh,
    Face        face,
    const auto& ring,
    size_t      a,
    size_t      b,
    size_t      c,
    Triangle&   triangle,
    Bounds&     box) {
    const auto p = Position(mesh, ring[a]), q = Position(mesh, ring[b]);
    const auto r       = Position(mesh, ring[c]);
    const auto normal  = glm::cross(q - p, r - p);
    const auto squared = glm::dot(normal, normal);
    if (!(squared > 0) || !std::isfinite(squared)) {
        return false;
    }

    /*
     * Only original polygon edges may be shared by different faces.
     */
    const auto adjacent = [&](size_t i, size_t j) {
        return (i + 1) % ring.size() == j || (j + 1) % ring.size() == i;
    };
    const unsigned edges = adjacent(b, c) | (adjacent(c, a) << 1) | (adjacent(a, b) << 2);
    triangle             = {
        {ring[a], ring[b], ring[c]},
        face, edges
    };
    box = {glm::min(p, glm::min(q, r)), glm::max(p, glm::max(q, r))};
    return true;
}

/**
 * @brief Uses the modeling diagonal policy for a four-corner perimeter.
 * @param mesh Mesh owning the corners.
 * @param ring Four vertices in perimeter order.
 * @param indices Output for two triples of perimeter indices.
 * @return True for a complete split.
 */
bool ContactQuad(const auto& mesh, const auto& ring, uint32_t* indices) {
    using Vec                  = glm::vec<3, Scalar>;
    constexpr uint32_t kLoop[] = {0, 1, 2, 3};
    return XOS::TS::Detail::SplitQuad(
               Vec(Position(mesh, ring[0])),
               Vec(Position(mesh, ring[1])),
               Vec(Position(mesh, ring[2])),
               Vec(Position(mesh, ring[3])),
               kLoop,
               indices) == 6;
}

/**
 * @brief Writes disjoint output ranges when every live face has the same degree.
 * @param mesh Verified topology with dense face slots.
 * @param triangles Destination in face order.
 * @param boxes Destination in triangle order.
 * @return False to retry mixed rings or collect diagnostics in the general traversal.
 */
template <size_t Degree>
bool UniformContacts(
    const Mesh&            mesh,
    std::vector<Triangle>& triangles,
    std::vector<Bounds>&   boxes) {
    static_assert(Degree == 3 || Degree == 4);
    const size_t count = mesh.FacesCount() * (Degree - 2);
    triangles.resize(count);
    boxes.resize(count);
    std::atomic<bool> complete{true};
    Base::ParallelFor(mesh.FacesCount(), 2048, [&](size_t i) {
        const Face                 face(i);
        const auto                 first = mesh.GetHalfedge(face);
        auto                       side  = first;
        std::array<Vertex, Degree> ring;
        for (auto& vertex : ring) {
            vertex = mesh.ToVertex(side);
            side   = mesh.NextHalfedge(side);
        }
        if (side != first) {
            complete.store(false, std::memory_order_relaxed);
            return;
        }
        if constexpr (Degree == 3) {
            if (!WriteContact(mesh, face, ring, 0, 1, 2, triangles[i], boxes[i])) {
                complete.store(false, std::memory_order_relaxed);
            }
        } else {
            uint32_t t[6];
            if (!ContactQuad(mesh, ring, t) ||
                !WriteContact(mesh, face, ring, t[0], t[1], t[2], triangles[2 * i], boxes[2 * i]) ||
                !WriteContact(
                    mesh, face, ring, t[3], t[4], t[5], triangles[2 * i + 1], boxes[2 * i + 1])) {
                complete.store(false, std::memory_order_relaxed);
            }
        }
    });
    if (complete.load(std::memory_order_relaxed)) {
        return true;
    }
    triangles.clear();
    boxes.clear();
    return false;
}

/**
 * @brief Records the same quad diagonal as the modeling tessellator and projects larger faces.
 * @param mesh Mesh with verified face cycles.
 * @param coordinates Current points or planned positions without a writable mesh.
 * @param selected Optional list of face slots for a local edit, empty for all faces.
 * @param triangles Receives original vertex handles and the edges belonging to the mesh.
 * @param boxes Receives a tight box per nondegenerate triangle in the same order.
 * @param verified True only for previously validated face cycles.
 * @param unresolved Optional output for unusable faces. Null stops at the first failure.
 * @param unchanged Verified face slots with unmodified vertex identifiers and positions.
 * @return False when a complete tessellation is required but unavailable.
 */
bool Triangulate(
    const Mesh&                    mesh,
    const auto&                    coordinates,
    std::span<const Face>          selected,
    std::vector<Triangle>&         triangles,
    std::vector<Bounds>&           boxes,
    bool                           verified,
    std::vector<Face>*             unresolved,
    std::span<const unsigned char> unchanged = {}) {
    /*
     * Side counts predict the degree but do not prove it. Every ring must close
     * at the expected corner before the preallocated output can be used.
     */
    const auto faces = mesh.FacesCount();
    if (selected.empty() && unchanged.empty() && verified &&
        std::is_same_v<std::remove_cvref_t<decltype(coordinates)>, Mesh> && faces >= 1024 &&
        mesh.FacesSize() == faces && triangles.empty() && boxes.empty()) {
        const auto degree = mesh.Valence(Face(0));
        if ((degree == 3 && UniformContacts<3>(mesh, triangles, boxes)) ||
            (degree == 4 && UniformContacts<4>(mesh, triangles, boxes))) {
            return true;
        }
    }

    using Vec = glm::vec<3, Scalar>;
    XOS::TS::Detail::EarClipper clipper;
    std::vector<Vertex>         ring;
    std::vector<glm::dvec2>     projected;
    std::vector<Halfedge>       sides;
    const auto count = verified ? mesh.HalfedgesCount() - 2 * mesh.FacesCount() : mesh.FacesCount();
    if (unchanged.empty() && selected.empty()) {
        triangles.reserve(count);
        boxes.reserve(count);
    }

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
                const auto point  = Position(coordinates, vertex);
                if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
                    return false;
                }
                ring.push_back(vertex);
            }
        }

        const auto append = [&](size_t a, size_t b, size_t c) {
            return WriteContact(
                coordinates, face, ring, a, b, c, triangles.emplace_back(), boxes.emplace_back());
        };
        if (ring.size() == 3) {
            return append(0, 1, 2);
        }
        if (ring.size() == 4) {
            uint32_t indices[6];
            return ContactQuad(coordinates, ring, indices) &&
                   append(indices[0], indices[1], indices[2]) &&
                   append(indices[3], indices[4], indices[5]);
        }

        /*
         * A bisected quad still has four control corners. Splitting the
         * incident triangle at the stored midpoint keeps both halves of the
         * edge. Clipping the rounded midpoint as an ear could give both
         * incident faces the same thin triangle. Never discard the midpoint.
         */
        if (ring.size() == 5) {
            for (unsigned i = 0; i < 5; ++i) {
                const auto  a = (i + 4) % 5, b = (i + 1) % 5;
                const auto& p = coordinates.GetPosition(ring[a]);
                const auto& q = coordinates.GetPosition(ring[b]);
                const auto& m = coordinates.GetPosition(ring[i]);
                if (m[0] != std::midpoint(p[0], q[0]) || m[1] != std::midpoint(p[1], q[1]) ||
                    m[2] != std::midpoint(p[2], q[2])) {
                    continue;
                }
                const uint32_t loop[] = {a, b, (i + 2) % 5, (i + 3) % 5};
                uint32_t       indices[6];
                if (XOS::TS::Detail::SplitQuad(
                        Vec(Position(coordinates, ring[a])),
                        Vec(Position(coordinates, ring[b])),
                        Vec(Position(coordinates, ring[loop[2]])),
                        Vec(Position(coordinates, ring[loop[3]])),
                        loop,
                        indices) != 6) {
                    return false;
                }
                for (unsigned j : {0u, 3u}) {
                    const auto* t = indices + j;
                    unsigned    k = 0;
                    while (k < 3 && (t[k] != a || t[(k + 1) % 3] != b)) {
                        ++k;
                    }
                    if (k == 3) {
                        if (!append(t[0], t[1], t[2])) {
                            return false;
                        }
                    } else {
                        const auto c = t[(k + 2) % 3];
                        if (!append(a, i, c) || !append(i, b, c)) {
                            return false;
                        }
                    }
                }
                return true;
            }
        }

        /*
         * Work relative to a local origin so the dropped coordinate is selected
         * by the shape of the contour rather than its distance from the origin.
         */
        const auto origin = Position(coordinates, ring.front());
        glm::dvec3 area(0), last(0);
        for (auto vertex : ring) {
            const auto delta = Position(coordinates, vertex) - origin;
            area += glm::cross(last, delta);
            last = delta;
        }
        const auto magnitude = glm::abs(area);
        const int  drop      = magnitude.x >= magnitude.y && magnitude.x >= magnitude.z ? 0
                               : magnitude.y >= magnitude.z                             ? 1
                                                                                        : 2;
        const int  u = (drop + 1) % 3, v = (drop + 2) % 3;
        projected.clear();
        for (auto vertex : ring) {
            const auto point = Position(coordinates, vertex) - origin;
            projected.emplace_back(point[u], point[v]);
        }

        /*
         * A bent polygon can contain an edge parallel to the dropped axis.
         * Project along the area normal in that case so the edge survives.
         * All triangles are still tested in the original three dimensions.
         */
        if (area[drop] != 0 &&
            (projected.front() == projected.back() ||
             std::adjacent_find(projected.begin(), projected.end()) != projected.end())) {
            const glm::dvec2 slope(area[u] / area[drop], area[v] / area[drop]);
            for (size_t i = 0; i < ring.size(); ++i) {
                projected[i] -= slope * (Position(coordinates, ring[i])[drop] - origin[drop]);
            }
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

    if (!selected.empty()) {
        return std::all_of(selected.begin(), selected.end(), process);
    }
    for (auto face : mesh.Faces()) {
        if (!unchanged.empty() && unchanged[face.Index()]) {
            continue;
        }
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
 * @brief Selects a projected coordinate only for severely overlapping triangle boxes.
 * @param mesh Source mesh with finite points for every indexed triangle.
 * @param triangles Contact triangles aligned with the original boxes.
 * @param boxes Cartesian boxes updated in place when one projection tightens their bounds.
 * @return Displaced Cartesian intervals, empty when no projection is worthwhile.
 */
std::vector<glm::dvec2>
ProjectBounds(const Mesh& mesh, std::span<const Triangle> triangles, std::span<Bounds> boxes) {
    constexpr size_t kMinimumCount  = 4096;
    constexpr double kCoverageLimit = 32;
    if (boxes.size() < kMinimumCount) {
        return {};
    }

    /*
     * Large, slender faces can have nearly identical Cartesian bounds. Estimate
     * overdraw on each coordinate plane before allocating auxiliary storage.
     */
    Bounds     world;
    glm::dvec3 coverage(0);
    for (const auto& box : boxes) {
        world.Extend(box);
        const auto size = box.high_ - box.low_;
        coverage += size * glm::dvec3(size.y, size.z, size.x);
    }
    const auto span  = world.high_ - world.low_;
    int        x     = -1;
    double     worst = kCoverageLimit;
    for (int i = 0; i < 3; ++i) {
        const auto area = span[i] * span[(i + 1) % 3];
        if (area > 0 && coverage[i] > worst * area) {
            worst = coverage[i] / area;
            x     = i;
        }
    }
    if (x < 0) {
        return {};
    }

    /*
     * On either side of y=0, x/abs(y) inside a triangle is a weighted
     * average of its corner ratios with positive weights. Compress this
     * monotonically to x/(abs(x)+abs(y)). Any real intersection must
     * overlap in this coordinate as well as in the original y and z.
     * Across the pole, or close to it, retain the whole interval.
     */
    const int        y        = (x + 1) % 3;
    const double     cx       = std::midpoint(world.low_[x], world.high_[x]);
    const double     cy       = std::midpoint(world.low_[y], world.high_[y]);
    const double     scale    = std::max({span.x, span.y, span.z});
    constexpr double kPadding = 1e-6;
    const double     guard    = scale * kPadding;
    const auto       interval = [&](size_t i) {
        if (boxes[i].low_[y] - cy <= guard && boxes[i].high_[y] - cy >= -guard) {
            return glm::dvec2(-1, 1);
        }
        double low = 1, high = -1;
        for (auto vertex : triangles[i].vertices_) {
            const auto&  p = mesh.GetPosition(vertex);
            const double a = p[x] - cx, b = p[y] - cy;
            const double denominator = std::abs(a) + std::abs(b);
            if (!std::isfinite(denominator) || !(denominator > guard)) {
                return glm::dvec2(-1, 1);
            }
            const auto ratio = a / denominator;
            low              = std::min(low, ratio);
            high             = std::max(high, ratio);
        }
        return glm::dvec2(low - kPadding, high + kPadding);
    };

    /*
     * The change of coordinates is useful only when it tightens the boxes.
     * The sample controls performance alone, never contact classification.
     */
    double           original = 0, projected = 0;
    constexpr size_t kSamples = 256;
    for (size_t j = 0; j < kSamples; ++j) {
        const auto i     = j * (boxes.size() - 1) / (kSamples - 1);
        const auto range = interval(i);
        original += boxes[i].high_[x] - boxes[i].low_[x];
        projected += (range.y - range.x) * span[x] * .5;
    }
    if (!(4 * projected < original)) {
        return {};
    }

    /*
     * Replace just one interval, retaining its original bounds for the Cartesian
     * rejection test. This needs two additional doubles per triangle instead of six.
     */
    std::vector<glm::dvec2> result(boxes.size());
    Base::ParallelFor(result.size(), 4096, [&](size_t i) {
        const auto range  = interval(i);
        result[i]         = {boxes[i].low_[x], boxes[i].high_[x]};
        boxes[i].low_[x]  = range.x * (span[x] * .5);
        boxes[i].high_[x] = range.y * (span[x] * .5);
    });
    return result;
}

/**
 * @brief Distinguishes intended shared features from penetration and coincident geometry.
 * @param mesh Validated source of vertex positions.
 * @param first Triangle from the candidate surface.
 * @param second Distinct triangle whose bounds overlap the first.
 * @return True when the pair meets outside its shared vertices or its common edge.
 */
bool InvalidContact(const Mesh& mesh, const Triangle& first, const Triangle& second) {
    return XOS::TS::Detail::TriangleContact::InvalidContact(
        first, second, [&](Vertex vertex) { return Position(mesh, vertex); });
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
    return Triangulate(mesh, mesh, {}, triangles, boxes, true, nullptr);
}

/**
 * @brief Reads the proposed endpoint of a movement without publishing any coordinates.
 * @param mesh Immutable source mesh.
 * @param faces All polygons incident to the moving vertices.
 * @param moved Selected vertex flags in slot order.
 * @param targets Absolute positions for flagged slots.
 * @param triangles Complete endpoint triangles of the requested faces.
 * @param boxes Bounds in triangle order.
 * @return True if all requested polygons have a nondegenerate decomposition.
 */
bool Detail::ContactPatch(
    const Mesh&                   mesh,
    std::span<const Face>         faces,
    std::span<const uint8_t>      moved,
    std::span<const Point>        targets,
    std::vector<ContactTriangle>& triangles,
    std::vector<Bounds>&          boxes) {
    struct Coordinates {
        /**
         * @brief Source coordinates and immutable proposed overrides.
         */
        const Mesh&              mesh_;
        std::span<const uint8_t> moved_;
        std::span<const Point>   targets_;

        /**
         * @brief Fetches an endpoint without touching an input property.
         * @param v Live vertex handle.
         * @return Planned point or its original coordinate.
         */
        const Point& GetPosition(Vertex v) const {
            return moved_[v.Index()] ? targets_[v.Index()] : mesh_.GetPosition(v);
        }
    };

    if (moved.empty() && targets.empty()) {
        return faces.empty() || Triangulate(mesh, mesh, faces, triangles, boxes, true, nullptr);
    }
    const Coordinates coordinates{mesh, moved, targets};
    return faces.empty() || Triangulate(mesh, coordinates, faces, triangles, boxes, true, nullptr);
}

/**
 * @brief Shares one broad phase between first-hit checks and complete face selection queries.
 * @param mesh Read-only surface under inspection.
 * @param verified True for a previously inspected halfedge complex.
 * @param pairs Optional destination for all detected face pairs. Null stops on the first hit.
 * @param unresolved Optional destination for faces omitted from tessellation.
 * @param index Optional spatial data retained in model coordinates for the next edit.
 * @param previous Optional immutable input for a topology-changing edit.
 * @return True only if every polygon was processed without an illegal contact.
 */
bool Detail::ScanContacts(
    const Mesh&            mesh,
    bool                   verified,
    std::vector<FacePair>* pairs,
    std::vector<Face>*     unresolved,
    ContactIndex*          index,
    const ContactIndex*    previous) {
    std::vector<Triangle> triangles;
    std::vector<Bounds>   boxes;
    /*
     * The retained index covers unchanged versus unchanged pairs. Query it
     * for changed versus unchanged pairs, then test changed versus changed
     * with the ordinary broad phase below. Never reuse an invalid input or
     * build an incomplete output index.
     */
    std::vector<unsigned char> unchanged;
    if (verified && !index && previous && previous->source_ && mesh.FacesCount() >= 128) {
        unchanged = previous->Unchanged(mesh);
    }
    if (!Triangulate(mesh, mesh, {}, triangles, boxes, verified, unresolved, unchanged) ||
        triangles.size() > std::numeric_limits<uint32_t>::max() / 2) {
        return false;
    }

    if (!unchanged.empty() && !previous->CheckChanges(mesh, unchanged, triangles, boxes, pairs)) {
        return false;
    }
    const auto original = ProjectBounds(mesh, triangles, boxes);
    BoxTree    tree;
    tree.BuildForOverlap(boxes);
    std::atomic<bool>                  valid{true};
    constexpr size_t                   kBatch  = 64;
    const auto                         queries = tree.PairQueryCount();
    const auto                         batches = (queries + kBatch - 1) / kBatch;
    std::vector<std::vector<FacePair>> results(pairs ? batches : 0);

    /*
     * Neighboring queries can have very different contact counts. Hand out
     * whole batches dynamically while keeping one output range per batch.
     */
    const auto          workers = std::min<size_t>(Base::Concurrency(), (batches + 3) / 4);
    std::atomic<size_t> next{0};
    Base::ParallelFor(workers, 1, [&](size_t) {
        while (valid.load(std::memory_order_relaxed)) {
            const auto ticket = next.fetch_add(1, std::memory_order_relaxed);
            if (ticket >= batches) {
                break;
            }

            /*
             * Alternate both ends for first-hit queries. New patches are
             * often appended after the original mesh. Keep each batch
             * contiguous and visit it exactly once even for an odd count.
             */
            const auto batch =
                pairs ? ticket : (ticket % 2 ? batches - 1 - ticket / 2 : ticket / 2);
            const size_t end = std::min((batch + 1) * kBatch, queries);
            for (size_t q = batch * kBatch; q < end && valid.load(std::memory_order_relaxed); ++q) {
                tree.OverlapPairs(boxes, q, [&](uint32_t i, uint32_t j) {
                    if ((!original.empty() &&
                         (original[i].x > original[j].y || original[j].x > original[i].y)) ||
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
    if (!valid.load(std::memory_order_relaxed) || (pairs && !pairs->empty()) ||
        (unresolved && !unresolved->empty())) {
        return false;
    }
    if (index) {
        /*
         * The optional angular broad phase changes one axis of every box.
         * Only that uncommon case needs a new tree for model-space queries.
         */
        if (!original.empty()) {
            Base::ParallelFor(triangles.size(), 4096, [&](size_t i) {
                Bounds box;
                for (auto v : triangles[i].vertices_) {
                    box.Extend(Position(mesh, v));
                }
                boxes[i] = box;
            });
            tree.BuildForOverlap(boxes);
        }
        index->tree_      = std::move(tree);
        index->triangles_ = std::move(triangles);
    }
    return true;
}

/**
 * @brief Checks a deformation against the topology verified at the start of its transaction.
 * @param verified Immutable inspected input.
 * @param candidate Updated positions and optional attribute columns on the same topology.
 * @return True for an admissible update with a complete global contact check.
 */
bool Detail::ValidPositionUpdate(const Mesh& verified, const Mesh& candidate) {
    return TroubleshootInspector(&candidate).IsValidUpdate(verified) &&
           ScanContacts(candidate, true, nullptr, nullptr);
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
