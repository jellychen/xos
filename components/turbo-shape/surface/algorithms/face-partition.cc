/**
 * @file face-partition.cc
 * @brief Partitions checked polygons and stabilizes clipped rims without moving vertices.
 */

#include "face-partition.h"

#include "contact-query.h"
#include "surface/doctor/doctor.h"
#include "surface/scoped-recycler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

namespace XOS::TS::Surface::Detail {

namespace {

/**
 * @brief Accumulates reusable local connectivity for one polygon at a time.
 */
class Partition {
public:

    /**
     * @brief Inserts only the diagonals still needed after merging convex neighbors.
     * @param mesh Private snapshot of a certified polygon mesh.
     * @param triangles Ordered triangles of one source face.
     * @param inherit Optional receiver of parent and child slots.
     * @param limit Positive for freshly clipped faces.
     * @return False for ambiguous diagonals or inconsistent loop topology.
     */
    bool Split(
        Mesh&                            mesh,
        std::span<const ContactTriangle> triangles,
        const InheritFace&               inherit,
        double                           limit) {
        if (triangles.size() == 1) {
            return true;
        }
        const Face face = triangles.front().owner_;
        points_.clear();
        sides_.clear();
        for (auto h : mesh.Halfedges(face)) {
            const auto& p = mesh.ToVertexPosition(h);
            points_.emplace_back(p[0], p[1], p[2]);
            sides_.push_back(h);
        }
        const auto count = points_.size();
        if (count != triangles.size() + 2) {
            return false;
        }
        normal_ = glm::dvec3(0);
        for (size_t i = 2; i < count; ++i) {
            normal_ += glm::cross(points_[i - 1] - points_[0], points_[i] - points_[0]);
        }
        bool concave = false, planar = true;
        for (size_t i = 0; i < count; ++i) {
            concave |= !Convex((i + count - 1) % count, i, (i + 1) % count);
            const auto d = points_[i] - points_[0];
            planar &=
                std::abs(glm::dot(d, normal_)) <=
                32 * std::numeric_limits<double>::epsilon() * glm::length(d) * glm::length(normal_);
        }
        if (!concave && limit == 0) {
            return true;
        }
        if (slots_.empty()) {
            slots_.resize(mesh.VerticesSize());
        }
        for (size_t i = 0; i < count; ++i) {
            slots_[mesh.ToVertex(sides_[i]).Index()] = i;
        }
        Build(triangles);
        if (order_.size() != 2 * (count - 3)) {
            return false;
        }

        if (limit > 0) {
            /*
             * Clipped pieces are planar before conversion to Surface coordinates.
             * Preserve the complete perimeter and materialize only a replacement
             * diagonal for a triangle too thin at the current modeling scale.
             */
            if (!ImproveDiagonals(limit * limit)) {
                return true;
            }
            OrderDiagonals();
        } else if (planar && ImproveDiagonals(0)) {
            OrderDiagonals();
        }

        /*
         * Process nested intervals before their parent. Remaining endpoints
         * then always lie on the original face, including shared chord ends.
         */
        for (size_t i = 0; i < order_.size(); i += 2) {
            auto a = order_[i], b = order_[i + 1];
            if (start_[a] > start_[b]) {
                std::swap(a, b);
            }
            const auto u = start_[a], v = start_[b];
            if (u != start_[next_[b]] || v != start_[next_[a]] || u >= v) {
                return false;
            }
            if (limit == 0 && planar && Convex(start_[prev_[a]], u, start_[next_[next_[b]]]) &&
                Convex(start_[prev_[b]], v, start_[next_[next_[a]]])) {
                Join(prev_[a], next_[b]);
                Join(prev_[b], next_[a]);
                continue;
            }
            const auto h = sides_[u], k = sides_[v];
            if (mesh.GetFace(h) != face || mesh.GetFace(k) != face || mesh.NextHalfedge(h) == k ||
                mesh.NextHalfedge(k) == h ||
                mesh.FindHalfedge(mesh.ToVertex(h), mesh.ToVertex(k)).IsValid()) {
                return false;
            }
            sides_[v] = mesh.InsertEdge(h, k);
            if (inherit) {
                inherit(face, mesh.GetFace(mesh.OppositeHalfedge(sides_[v])));
            }
        }
        return true;
    }

private:

    /**
     * @brief Tests a turn against the oriented area of the initial contour.
     * @param a Preceding corner.
     * @param b Current corner.
     * @param c Following corner.
     * @return True for a convex or straight turn.
     */
    bool Convex(size_t a, size_t b, size_t c) const {
        return glm::dot(glm::cross(points_[b] - points_[a], points_[c] - points_[b]), normal_) >= 0;
    }

    /**
     * @brief Links two directed sides of a virtual polygon.
     * @param a Incoming side.
     * @param b Outgoing side.
     */
    void Join(size_t a, size_t b) {
        next_[a] = b;
        prev_[b] = a;
    }

    /**
     * @brief Orders paired internal diagonals by increasing end then decreasing start.
     * @param triangles Inspected decomposition in the original vertex slots.
     */
    void Build(std::span<const ContactTriangle> triangles) {
        const auto size = 3 * triangles.size();
        start_.resize(size);
        next_.resize(size);
        prev_.resize(size);
        order_.clear();
        for (size_t i = 0; i < triangles.size(); ++i) {
            const auto&           vertices = triangles[i].vertices_;
            std::array<size_t, 3> ring{};
            for (size_t j = 0; j < 3; ++j) {
                ring[j] = slots_[vertices[j].Index()];
            }
            std::sort(ring.begin(), ring.end());
            for (size_t j = 0; j < 3; ++j) {
                const auto a = ring[j], b = ring[(j + 1) % 3];
                const auto side = 3 * i + j;
                start_[side]    = a;
                Join(side, 3 * i + (j + 1) % 3);
                if ((a + 1) % points_.size() != b) {
                    order_.push_back(side);
                }
            }
        }
        OrderDiagonals();
    }

    /**
     * @brief Places both directions of each chord adjacent in clipping order.
     */
    void OrderDiagonals() {
        const auto key = [&](size_t side) {
            const auto a = start_[side], b = start_[next_[side]];
            return std::pair(std::max(a, b), points_.size() - std::min(a, b));
        };
        std::sort(
            order_.begin(), order_.end(), [&](size_t a, size_t b) { return key(a) < key(b); });
    }

    /**
     * @brief Computes the squared minimum altitude of a positively wound triangle.
     * @param a First original corner.
     * @param b Second original corner.
     * @param c Third original corner.
     * @return Zero for a degenerate or inverted triangle.
     */
    double Quality(size_t a, size_t b, size_t c) const {
        const auto x = points_[b] - points_[a], y = points_[c] - points_[a], z = y - x;
        const auto area = glm::cross(x, y);
        if (glm::dot(area, normal_) <= 0) {
            return 0;
        }
        return glm::dot(area, area) / std::max({glm::dot(x, x), glm::dot(y, y), glm::dot(z, z)});
    }

    /**
     * @brief Rotates planar diagonals only if both replacement triangles clear the old minimum.
     * @param minimum Squared altitude limit for contact repair, or zero for cage optimization.
     * @return True if the chord order needs rebuilding.
     */
    bool ImproveDiagonals(double minimum) {
        size_t retained = 0;
        for (size_t i = 0; i < order_.size(); i += 2) {
            const auto a = order_[i], b = order_[i + 1];
            const auto pa = prev_[a], na = next_[a], pb = prev_[b], nb = next_[b];
            const auto u = start_[a], v = start_[b], x = start_[pa], y = start_[pb];
            if (u != start_[nb] || v != start_[na]) {
                continue;
            }

            /*
             * A rounded point on a cut rim can form a microscopic ear.
             * Change only the interior diagonal. All perimeter coordinates,
             * seam handles and the adjacent pairs in order_ remain intact.
             */
            const auto before   = std::min(Quality(u, v, x), Quality(v, u, y));
            const auto required = std::max(before, minimum);
            if ((minimum > 0 && before > minimum) || Quality(x, y, v) <= required ||
                Quality(y, x, u) <= required) {
                continue;
            }
            start_[a] = x;
            start_[b] = y;
            Join(a, pb);
            Join(pb, na);
            Join(na, a);
            Join(b, pa);
            Join(pa, nb);
            Join(nb, b);
            if (minimum > 0) {
                order_[retained]     = a;
                order_[retained + 1] = b;
            }
            retained += 2;
        }
        if (minimum > 0) {
            order_.resize(retained);
        }
        return retained > 0;
    }

    /**
     * @brief Original contour and current incoming halfedge per corner.
     */
    std::vector<glm::dvec3> points_;
    std::vector<Halfedge>   sides_;
    glm::dvec3              normal_{};

    /**
     * @brief Mesh vertex to local corner, virtual side links and pending chords.
     */
    std::vector<size_t> slots_, start_, prev_, next_, order_;
};

/**
 * @brief Partitions inspected polygons without changing the numbering of existing elements.
 * @param mesh Private working branch with complete cycles.
 * @param inherit Optional receiver of parent and child slots.
 * @param selected Empty for all faces, otherwise a mask of diagnosed contact polygons.
 * @param limit Model-space altitude threshold, zero for ordinary cage construction.
 * @return True after all requested partitions succeed.
 */
bool PartitionFaces(
    Mesh&                    mesh,
    const InheritFace&       inherit,
    std::span<const uint8_t> selected,
    double                   limit) {
    std::vector<ContactTriangle>         triangles;
    std::vector<XOS::TS::Detail::Bounds> boxes;
    if (mesh.FacesCount() && !ContactGeometry(mesh, triangles, boxes)) {
        return false;
    }
    Partition partition;
    for (size_t first = 0; first < triangles.size();) {
        const auto face = triangles[first].owner_;
        size_t     end  = first + 1;
        while (end < triangles.size() && triangles[end].owner_ == face) {
            ++end;
        }
        if ((selected.empty() || selected[face.Index()]) &&
            !partition.Split(
                mesh, std::span(triangles).subspan(first, end - first), inherit, limit)) {
            return false;
        }
        first = end;
    }
    return true;
}

/**
 * @brief Screens out disjoint point and edge contacts that a diagonal cannot resolve.
 * @param mesh Verified halfedge topology.
 * @param group Intersecting faces in one region.
 * @return True when the region contains a pair with a shared topological vertex.
 */
bool HasSharedCorner(const Mesh& mesh, const Doctor::IntersectionGroup& group) {
    for (const auto& pair : group.pairs_) {
        for (auto h : mesh.Halfedges(pair[0])) {
            if (mesh.FindHalfedgePointTo(pair[1], mesh.ToVertex(h)).IsValid()) {
                return true;
            }
        }
    }
    return false;
}

}

/**
 * @brief Replaces unstable slivers at diagnosed contacts and rechecks the entire solid.
 * @param mesh Private mesh after conversion of clipping coordinates.
 * @param firstFace First eligible face slot. Earlier polygons are never subdivided.
 * @param inherit Optional receiver of parent and child slots.
 * @param audit Initial inspection, including the global altitude threshold.
 * @return True for a clean solid with no remaining defect.
 */
bool StabilizeClipping(
    Mesh&              mesh,
    Doctor::Report     audit,
    size_t             firstFace,
    const InheritFace& inherit) {
    const ScopedRecycler isolated;
    while (!audit.IsClean()) {
        if (!audit.watertight_ || !audit.complete_ || audit.intersections_.empty() ||
            !audit.degenerate_faces_.empty() || !audit.degenerate_edges_.empty() ||
            !audit.invalid_vertices_.empty() || !audit.isolated_vertices_.empty()) {
            return false;
        }
        const auto           count = mesh.FacesSize();
        std::vector<uint8_t> selected(count);
        for (const auto& group : audit.intersections_) {
            if (!HasSharedCorner(mesh, group)) {
                return false;
            }
            for (auto face : group.faces_) {
                if (face.Index() >= firstFace) {
                    selected[face.Index()] = 1;
                }
            }
        }

        /*
         * One split may expose a different ear on the remaining polygon.
         * Each pass must consume at least one diagonal from the finite
         * tessellation budget. A stagnant or still invalid result fails.
         */
        if (!PartitionFaces(mesh, inherit, selected, audit.length_) || mesh.FacesSize() <= count) {
            return false;
        }
        audit = Doctor::Inspect(mesh);
    }
    return true;
}

/**
 * @brief Selects stable diagonals for a newly constructed section polygon.
 * @param mesh Surface under construction.
 * @param face Newly attached cap with an oriented boundary.
 * @param limit Altitude below which rounding the section to mesh precision dominates.
 * @return True when all required chords could be inserted.
 */
bool PartitionCap(Mesh& mesh, Face face, double limit) {
    std::vector<ContactTriangle>         triangles;
    std::vector<XOS::TS::Detail::Bounds> boxes;
    std::vector<Face>                    pending{face};
    Partition                            partition;
    while (!pending.empty()) {
        const auto cap = pending.back();
        pending.pop_back();
        if (mesh.Valence(cap) <= 3) {
            continue;
        }

        /*
         * A new diagonal changes the ear order in both children. Revisit only
         * those smaller polygons. Every split spends at least one of the
         * original n - 3 diagonals and leaves the neighboring walls untouched.
         */
        const auto first = mesh.FacesSize();
        triangles.clear();
        boxes.clear();
        if (!ContactPatch(mesh, std::span(&cap, 1), {}, {}, triangles, boxes) ||
            triangles.empty() || !partition.Split(mesh, triangles, {}, limit)) {
            return false;
        }
        if (mesh.FacesSize() > first) {
            pending.push_back(cap);
            for (size_t i = first; i < mesh.FacesSize(); ++i) {
                pending.emplace_back(i);
            }
        }
    }
    return true;
}

/**
 * @brief Inserts the internal edges needed for a convex subdivision cage.
 * @param mesh Private editable surface.
 * @param inherit Optional receiver of original and new face slots.
 * @return True if every polygon has a consistent partition.
 */
bool PartitionCage(Mesh& mesh, const InheritFace& inherit) {
    return PartitionFaces(mesh, inherit, {}, 0);
}

}
