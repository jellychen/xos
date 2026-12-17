/**
 * @file inspector-troubleshoot.cc
 * @brief Validates a surface through bounded incidence, fan and polygon traversals.
 */

#include "inspector-troubleshoot.h"

#include "base/parallel/parallel.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Maximum local degree for the allocation-free closed-ring test.
 */
constexpr size_t kLocalDegree = 12;

/**
 * @brief Counts one fan while checking ownership, unique neighbors and reciprocal links.
 * @param mesh Mesh with matching edge and halfedge storage sizes.
 * @param vertex Candidate vertex in an uncompressed slot range.
 * @return Number of distinct outgoing sides, or zero to request full diagnostics.
 */
size_t CountFan(const Mesh& mesh, Vertex vertex) {
    const auto& p = mesh.GetPosition(vertex);
    if (mesh.IsDeleted(vertex) || !std::isfinite(p[0]) || !std::isfinite(p[1]) ||
        !std::isfinite(p[2])) {
        return 0;
    }

    /*
     * Each successor of an incoming edge must start at this vertex. Checking
     * Prev(Next(h)) for every incoming edge proves both links are bijections.
     */
    std::array<Vertex, kLocalDegree> neighbors;
    const auto                       first = mesh.GetHalfedge(vertex);
    auto                             side  = first;
    for (size_t i = 0; i < neighbors.size(); ++i) {
        if (!mesh.Available(side) || mesh.FromVertex(side) != vertex) {
            return 0;
        }
        const auto target = mesh.ToVertex(side);
        if (!mesh.IsValid(target) || target == vertex ||
            std::find(neighbors.begin(), neighbors.begin() + i, target) != neighbors.begin() + i) {
            return 0;
        }
        neighbors[i]        = target;
        const auto incoming = mesh.OppositeHalfedge(side);
        side                = mesh.NextHalfedge(incoming);
        if (!mesh.IsValid(side) || mesh.PrevHalfedge(side) != incoming) {
            return 0;
        }
        if (side == first) {
            return i + 1;
        }
    }
    return 0;
}

/**
 * @brief Checks a closed polygon after every directed edge passed the fan traversal.
 * @param mesh Mesh with verified endpoints and reciprocal links.
 * @param face Candidate face owner.
 * @return The number of distinct corners, or zero for a rejected ring.
 */
size_t CountPolygon(const Mesh& mesh, Face face) {
    const auto first = mesh.GetHalfedge(face);
    if (mesh.IsDeleted(face) || !mesh.IsValid(first)) {
        return 0;
    }
    std::array<Vertex, kLocalDegree> corners;
    glm::dvec3                       origin(0), last(0), area(0);
    auto                             side = first;
    for (size_t i = 0; i < corners.size(); ++i) {
        const auto vertex = mesh.ToVertex(side);
        if (mesh.GetFace(side) != face ||
            std::find(corners.begin(), corners.begin() + i, vertex) != corners.begin() + i) {
            return 0;
        }
        corners[i]         = vertex;
        const auto&      p = mesh.GetPosition(vertex);
        const glm::dvec3 point(p[0], p[1], p[2]);
        if (i == 0) {
            origin = point;
        } else if (last == point) {
            return 0;
        } else {
            area += glm::cross(last - origin, point - origin);
        }
        last = point;
        side = mesh.NextHalfedge(side);
        if (side == first) {
            return i >= 2 && last != origin && glm::dot(area, area) > 0 ? i + 1 : 0;
        }
    }
    return 0;
}

/**
 * @brief Checks that disjoint owner cycles cover the entire halfedge range.
 * @param slots Number of expected owners.
 * @param sides Required number of distinct halfedges across all cycles.
 * @param count Bounded ring traversal returning zero for unsupported or invalid rings.
 * @return True if every owner passed and no side was left unreachable.
 */
template <class Count>
bool CoversAllSides(size_t slots, size_t sides, const Count& count) {
    constexpr size_t    kBatch = 512;
    std::vector<size_t> totals((slots + kBatch - 1) / kBatch);
    Base::ParallelFor(totals.size(), 2, [&](size_t batch) {
        const auto end = std::min(slots, (batch + 1) * kBatch);
        size_t     sum = 0;
        for (size_t i = batch * kBatch; i < end; ++i) {
            const size_t degree = count(i);
            if (!degree) {
                return;
            }
            sum += degree;
        }
        totals[batch] = sum;
    });
    size_t covered = 0;
    for (auto total : totals) {
        if (!total) {
            return false;
        }
        covered += total;
    }
    return covered == sides;
}

/**
 * @brief Checks coordinates and all edges of a previously verified face ring.
 * @param mesh Candidate retaining the original connectivity.
 * @param face Live face in that connectivity.
 * @return False for a nonfinite position, a collapsed edge or a zero area vector.
 */
bool ValidFaceGeometry(const Mesh& mesh, Face face) {
    const auto first = mesh.GetHalfedge(face);
    const auto point = [&](Halfedge side) {
        const auto& p = mesh.ToVertexPosition(side);
        return glm::dvec3(p[0], p[1], p[2]);
    };
    /*
     * A nonzero cross product proves that all three triangle edges are nonzero.
     * Keep the original summation order for longer polygons, where a collapsed
     * edge may coexist with a positive total area.
     */
    const auto second = mesh.NextHalfedge(first);
    const auto third  = mesh.NextHalfedge(second);
    const auto origin = point(first), b = point(second), c = point(third);
    auto       area = glm::cross(b - origin, c - origin);
    auto       side = mesh.NextHalfedge(third);
    if (side == first) {
        const auto squared = glm::dot(area, area);
        return squared > 0 && std::isfinite(squared);
    }
    if (origin == b || b == c) {
        return false;
    }
    auto   previous  = c;
    size_t remaining = mesh.HalfedgesSize();
    for (; side != first; side = mesh.NextHalfedge(side)) {
        const auto current = point(side);
        if (!remaining-- || current == previous) {
            return false;
        }
        area += glm::cross(previous - origin, current - origin);
        previous = current;
    }
    const auto squared = glm::dot(area, area);
    return previous != origin && squared > 0 && std::isfinite(squared);
}

}

/**
 * @brief Borrows a mesh for explicit, read-only diagnosis.
 * @param mesh Surface that must outlive the inspector.
 * @throws std::invalid_argument When the supplied mesh is null.
 */
TroubleshootInspector::TroubleshootInspector(const Mesh* mesh) : mesh_(mesh) {
    if (!mesh_) {
        throw std::invalid_argument("Surface inspection requires a mesh");
    }
}

/**
 * @brief Rechecks only the invariants that can change on a retained COW topology.
 * @param verified Immutable input that passed inspection with this closure policy.
 * @param requireClosed Require a nonempty, closed result, including after topology edits.
 * @return Whether the updated mesh satisfies the inherited policy.
 */
bool TroubleshootInspector::IsValidUpdate(const Mesh& verified, bool requireClosed) const {
    const Mesh& mesh = *mesh_;
    if (!mesh.SharesTopologyWith(verified)) {
        return mesh.IsManifoldSurface(requireClosed);
    }
    if (mesh.VerticesCount() != verified.VerticesCount() ||
        mesh.EdgesCount() != verified.EdgesCount() || mesh.FacesCount() != verified.FacesCount() ||
        mesh.HasGarbage() != verified.HasGarbage()) {
        return false;
    }
    if (mesh.SharesGeometryWith(verified)) {
        return true;
    }

    /*
     * A validated topology has no isolated vertices or wire edges. Its live faces
     * cover every vertex and edge, including single-sided boundary edges.
     */
    constexpr size_t  kBatch  = 512;
    const auto        slots   = mesh.FacesSize();
    const bool        deleted = mesh.HasGarbage();
    std::atomic<bool> valid{true};
    Base::ParallelFor((slots + kBatch - 1) / kBatch, 4, [&](size_t batch) {
        const size_t end = std::min(slots, (batch + 1) * kBatch);
        for (size_t i = batch * kBatch; i < end; ++i) {
            const Face face(i);
            if ((!deleted || !mesh.IsDeleted(face)) && !ValidFaceGeometry(mesh, face)) {
                valid.store(false, std::memory_order_relaxed);
                break;
            }
        }
    });
    return valid.load(std::memory_order_relaxed);
}

/**
 * @brief Checks every live slot, including elements unreachable from their representatives.
 * @param requireClosed Reject an empty mesh and all open rims for a solid result.
 * @throws std::runtime_error When connectivity, coordinates or cached counts are inconsistent.
 */
void TroubleshootInspector::Check(bool requireClosed) const {
    const auto& mesh        = *mesh_;
    const auto  vertexSlots = mesh.VerticesSize();
    const auto  sideSlots   = mesh.HalfedgesSize();
    if (requireClosed && !mesh.FacesCount()) {
        throw std::runtime_error("Solid has no faces");
    }
    if (sideSlots != 2 * mesh.EdgesSize()) {
        throw std::runtime_error("Mismatched halfedge and edge storage");
    }

    /*
     * Each directed edge has exactly one start vertex and one incident face in
     * a closed mesh. Distinct cycles of each kind cannot overlap once ownership
     * and unique corners are checked. Full coverage then excludes disconnected
     * fans, loose edges, support edges and orphan loops. Open, high-degree or
     * damaged inputs fall through to the general diagnostic traversal.
     */
    constexpr size_t kParallelThreshold = 8192;
    if (sideSlots >= kParallelThreshold && !mesh.HasGarbage() &&
        vertexSlots == mesh.VerticesCount() && sideSlots == mesh.HalfedgesCount() &&
        mesh.FacesSize() == mesh.FacesCount() &&
        CoversAllSides(
            vertexSlots, sideSlots, [&](size_t i) { return CountFan(mesh, Vertex(i)); }) &&
        CoversAllSides(
            mesh.FacesSize(), sideSlots, [&](size_t i) { return CountPolygon(mesh, Face(i)); })) {
        return;
    }

    /*
     * Count all incidence independently. Walking from a representative alone
     * cannot distinguish a closed fan from two disjoint fans sharing a vertex.
     */
    std::vector<IndexType> degree(vertexSlots);
    size_t                 sides = 0;
    for (size_t i = 0; i < sideSlots; ++i) {
        const Halfedge side(i);
        if (mesh.IsDeleted(side)) {
            continue;
        }
        ++sides;
        const auto next     = mesh.NextHalfedge(side);
        const auto previous = mesh.PrevHalfedge(side);
        const auto opposite = mesh.OppositeHalfedge(side);
        if (!mesh.Available(next) || !mesh.Available(previous) || !mesh.Available(opposite) ||
            mesh.PrevHalfedge(next) != side || mesh.NextHalfedge(previous) != side) {
            throw std::runtime_error("Invalid or nonreciprocal halfedge links");
        }

        const auto from = mesh.FromVertex(side);
        const auto to   = mesh.ToVertex(side);
        if (!mesh.Available(from) || !mesh.Available(to) || from == to ||
            mesh.FromVertex(next) != to) {
            throw std::runtime_error("Invalid halfedge endpoints");
        }
        /*
         * Distinct handles can still collapse to one point after a float conversion.
         * Use exact coordinate equality here to keep representable small features.
         */
        if ((i & 1u) == 0) {
            const auto& a = mesh.GetPosition(from);
            const auto& b = mesh.GetPosition(to);
            if (a[0] == b[0] && a[1] == b[1] && a[2] == b[2]) {
                throw std::runtime_error("Zero-length surface edge");
            }
        }

        const auto face = mesh.GetFace(side);
        if (requireClosed && !face.IsValid()) {
            throw std::runtime_error("Solid has an open boundary");
        }
        if ((face.IsValid() && !mesh.Available(face)) || mesh.GetFace(next) != face ||
            mesh.GetFace(opposite) == face) {
            throw std::runtime_error("Broken face loop, support edge or loose edge");
        }
        ++degree[from.Index()];
    }

    /*
     * Reuse one stamp per target vertex. A repeated neighbor within the same
     * fan would create parallel edges between the same pair of handles.
     */
    std::vector<size_t> stamp(vertexSlots);
    size_t              vertices = 0;
    for (size_t i = 0; i < vertexSlots; ++i) {
        const Vertex vertex(i);
        if (mesh.IsDeleted(vertex)) {
            continue;
        }
        ++vertices;
        const auto& point = mesh.GetPosition(vertex);
        if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || !std::isfinite(point[2])) {
            throw std::runtime_error("Nonfinite vertex position");
        }
        const auto first = mesh.GetHalfedge(vertex);
        if (!degree[i] || !mesh.Available(first)) {
            throw std::runtime_error("Missing vertex fan");
        }

        auto side = first;
        for (IndexType count = 0; count < degree[i]; ++count) {
            if (mesh.FromVertex(side) != vertex || (count && side == first)) {
                throw std::runtime_error("Disconnected vertex fans");
            }
            if (count && mesh.IsBoundary(side)) {
                throw std::runtime_error("Pinched boundary or interior boundary representative");
            }
            auto& mark = stamp[mesh.ToVertex(side).Index()];
            if (mark == vertices) {
                throw std::runtime_error("Duplicate directed edge");
            }
            mark = vertices;
            side = mesh.CwRotatedHalfedge(side);
        }
        if (side != first) {
            throw std::runtime_error("Unclosed vertex fan");
        }
    }

    /*
     * Mark each side exactly once. Subsequent visits catch overlapping cycles
     * and prevent malformed input from trapping a circulator in an endless loop.
     */
    std::vector<bool> visited(sideSlots);
    size_t            cycle = vertices;
    const auto        visit = [&](Halfedge start, Face face) {
        ++cycle;
        auto       side   = start;
        size_t     length = 0;
        glm::dvec3 origin(0), last(0), area(0);
        do {
            if (!mesh.Available(side) || visited[side.Index()] || mesh.GetFace(side) != face) {
                throw std::runtime_error("Invalid, repeated or unreachable face boundary");
            }
            visited[side.Index()] = true;
            const auto vertex     = mesh.ToVertex(side);
            auto&      mark       = stamp[vertex.Index()];
            if (mark == cycle) {
                throw std::runtime_error("Repeated corner in a polygon or rim");
            }
            mark = cycle;

            if (face.IsValid()) {
                const auto&      point = mesh.GetPosition(vertex);
                const glm::dvec3 position(point[0], point[1], point[2]);
                if (!length) {
                    origin = position;
                }
                const auto delta = position - origin;
                area += glm::cross(last, delta);
                last = delta;
            }
            ++length;
            side = mesh.NextHalfedge(side);
        } while (side != start);

        if (length < 3 || (face.IsValid() && !(glm::dot(area, area) > 0))) {
            throw std::runtime_error("Degenerate face or boundary");
        }
    };

    for (size_t i = 0; i < mesh.FacesSize(); ++i) {
        const Face face(i);
        if (!mesh.IsDeleted(face)) {
            visit(mesh.GetHalfedge(face), face);
        }
    }
    const size_t faces = cycle - vertices;
    for (size_t i = 0; i < sideSlots; ++i) {
        const Halfedge side(i);
        if (!visited[i] && !mesh.IsDeleted(side)) {
            visit(side, Face());
        }
    }

    const bool deleted = vertices != vertexSlots || sides != sideSlots || faces != mesh.FacesSize();
    if (vertices != mesh.VerticesCount() || sides != mesh.HalfedgesCount() ||
        faces != mesh.FacesCount() || deleted != mesh.HasGarbage()) {
        throw std::runtime_error("Inconsistent surface deletion counters");
    }
}

}
