/**
 * @file diagnose.cc
 * @brief Measures open boundaries, defects and connected regions of surface intersection.
 */

#include "doctor.h"

#include "geometry.h"
#include "sets.h"
#include "surface/algorithms/contact-query.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace XOS::TS::Surface::Doctor {

namespace {

using Surface::Detail::FacePair;

/**
 * @brief Checks proper crossings of nonadjacent edges when a polygon cannot be triangulated.
 * @param mesh Read-only input.
 * @param face Rejected face to inspect independently.
 * @return True for coplanar segments meeting in the interior of both edges.
 */
bool CrossedOutline(const Mesh& mesh, Face face) {
    std::vector<Halfedge> ring;
    if (!Surface::Detail::ReadRing(mesh, face, ring) || ring.size() < 4) {
        return false;
    }
    const auto point = [&](size_t i) {
        return Detail::Position(mesh, mesh.ToVertex(ring[i % ring.size()]));
    };
    for (size_t i = 0; i + 2 < ring.size(); ++i) {
        const auto p = point(i), a = point(i + 1) - p;
        for (size_t j = i + 2; j < ring.size(); ++j) {
            if (!i && j + 1 == ring.size()) {
                continue;
            }
            const auto   delta = point(j) - p, b = point(j + 1) - point(j);
            const auto   axis    = glm::cross(a, b);
            const double squared = glm::dot(axis, axis);
            const auto   bound   = glm::dot(glm::abs(delta), glm::abs(axis));
            if (!(squared > 0) || std::abs(glm::dot(axis, delta)) >
                                      32 * std::numeric_limits<double>::epsilon() * bound) {
                continue;
            }
            const double t = glm::dot(glm::cross(delta, b), axis);
            const double u = glm::dot(glm::cross(delta, a), axis);
            if (t > 0 && t < squared && u > 0 && u < squared) {
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Connects incident face pairs along the two intersecting sheets.
 * @param mesh Inspected surface.
 * @param pairs Sorted unique pairs of source faces.
 * @param groups Ordered selections for the resulting regions.
 */
void GroupPairs(
    const Mesh&                     mesh,
    const std::vector<FacePair>&    pairs,
    std::vector<IntersectionGroup>& groups) {
    /*
     * Nodes are pairs, not individual faces. Two distant piercings through
     * one large polygon stay separate unless the other faces also connect.
     */
    Detail::Sets          regions(pairs.size());
    std::vector<Halfedge> ring;
    for (size_t i = 0; i < pairs.size(); ++i) {
        for (size_t side = 0; side < 2; ++side) {
            const auto face = pairs[i][side], other = pairs[i][1 - side];
            if (!Surface::Detail::ReadRing(mesh, face, ring)) {
                continue;
            }
            for (auto h : ring) {
                const auto neighbor = mesh.GetFace(mesh.OppositeHalfedge(h));
                if (!mesh.Available(neighbor)) {
                    continue;
                }
                const FacePair next{std::min(neighbor, other), std::max(neighbor, other)};
                const auto     it = std::lower_bound(pairs.begin(), pairs.end(), next);
                if (it != pairs.end() && *it == next) {
                    regions.Join(i, size_t(it - pairs.begin()));
                }
            }
        }
    }

    std::vector<size_t> ids(pairs.size());
    for (size_t i = 0; i < pairs.size(); ++i) {
        const auto root = regions.Find(i);
        if (root == i) {
            ids[root] = groups.size();
            groups.emplace_back();
        }
        auto& group = groups[ids[root]];
        group.pairs_.push_back(pairs[i]);
        group.faces_.insert(group.faces_.end(), pairs[i].begin(), pairs[i].end());
    }
    for (auto& group : groups) {
        auto& faces = group.faces_;
        std::sort(faces.begin(), faces.end());
        faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
    }
}

/**
 * @brief Retains partial contacts while marking untriangulable inputs explicitly.
 * @param mesh Inspected surface.
 * @param verified Whether all rings passed a topology inspection.
 * @param groups Destination for connected contact pairs.
 * @param unresolved Destination for excluded faces.
 * @return Completion and intersection status.
 */
IntersectionStatus Collect(
    const Mesh&                     mesh,
    bool                            verified,
    std::vector<IntersectionGroup>& groups,
    std::vector<Face>&              unresolved) {
    groups.clear();
    unresolved.clear();
    std::vector<FacePair> pairs;
    if (Surface::Detail::ScanContacts(mesh, verified, &pairs, &unresolved)) {
        return IntersectionStatus::CLEAR;
    }
    for (auto face : unresolved) {
        if (CrossedOutline(mesh, face)) {
            pairs.push_back({face, face});
        }
    }
    if (!unresolved.empty()) {
        std::sort(pairs.begin(), pairs.end());
    }
    GroupPairs(mesh, pairs, groups);
    return unresolved.empty() && !pairs.empty() ? IntersectionStatus::INTERSECTING
                                                : IntersectionStatus::INCOMPLETE;
}

}

/**
 * @brief Checks every live side independently of the representative of each boundary.
 * @param mesh Input mesh.
 * @param openings Optional vector of unoccupied halfedges.
 * @return True for closed manifold connectivity.
 */
bool IsWatertight(const Mesh& mesh, std::vector<Halfedge>* openings) {
    if (openings) {
        openings->clear();
        for (auto side : mesh.Halfedges()) {
            if (mesh.IsBoundary(side)) {
                openings->push_back(side);
            }
        }
        if (!openings->empty()) {
            return false;
        }
    }
    return mesh.IsManifoldSurface(true);
}

/**
 * @brief Performs the early-out search without allocating face groups.
 * @param mesh Read-only input.
 * @return Incomplete for unresolved polygons unless a crossing is confirmed.
 */
IntersectionStatus CheckSelfIntersections(const Mesh& mesh) {
    std::vector<Face> unresolved;
    if (Surface::Detail::ScanContacts(mesh, mesh.IsManifoldSurface(), nullptr, &unresolved)) {
        return IntersectionStatus::CLEAR;
    }
    for (auto face : unresolved) {
        if (CrossedOutline(mesh, face)) {
            return IntersectionStatus::INTERSECTING;
        }
    }
    return unresolved.empty() ? IntersectionStatus::INTERSECTING : IntersectionStatus::INCOMPLETE;
}

/**
 * @brief Groups all detected intersections without exposing temporary triangle indices.
 * @param mesh Read-only input.
 * @param groups Output face selections.
 * @param unresolved Optional excluded face selection.
 * @return Status of the complete query.
 */
IntersectionStatus FindSelfIntersections(
    const Mesh&                     mesh,
    std::vector<IntersectionGroup>& groups,
    std::vector<Face>*              unresolved) {
    std::vector<Face> omitted;
    return Collect(mesh, mesh.IsManifoldSurface(), groups, unresolved ? *unresolved : omitted);
}

/**
 * @brief Examines all live slots, including those outside invalid face cycles.
 * @param mesh Read-only input.
 * @param options User tolerances in local units.
 * @return Independent diagnostic selections on this mesh version.
 * @throws std::invalid_argument If any tolerance is negative or nonfinite.
 */
Report Inspect(const Mesh& mesh, const Options& options) {
    for (double value :
         {options.relative_tolerance_,
          options.minimum_length_,
          options.minimum_area_,
          options.stitch_distance_}) {
        if (value < 0 || !std::isfinite(value)) {
            throw std::invalid_argument("Expected finite nonnegative surface tolerances");
        }
    }
    Report report;
    report.manifold_ = mesh.IsManifoldSurface();
    glm::dvec3 low(std::numeric_limits<double>::infinity()), high(-low);
    for (auto v : mesh.Vertices()) {
        const auto p = Detail::Position(mesh, v);
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            report.invalid_vertices_.push_back(v);
            continue;
        }
        if (!mesh.Available(mesh.GetHalfedge(v))) {
            report.isolated_vertices_.push_back(v);
        }
        low  = glm::min(low, p);
        high = glm::max(high, p);
    }
    const double scale   = high.x >= low.x ? glm::length(high - low) : 0;
    report.length_       = std::max(options.minimum_length_, options.relative_tolerance_ * scale);
    const double squared = report.length_ * report.length_;
    report.area_         = std::max(options.minimum_area_, 0.5 * squared);

    for (auto edge : mesh.Edges()) {
        const auto a = mesh.GetHalfedge(edge, 0), b = mesh.GetHalfedge(edge, 1);
        if (mesh.IsBoundary(a)) {
            report.open_halfedges_.push_back(a);
        }
        if (mesh.IsBoundary(b)) {
            report.open_halfedges_.push_back(b);
        }
        const auto u = mesh.ToVertex(a), v = mesh.ToVertex(b);
        if (!mesh.Available(u) || !mesh.Available(v)) {
            report.degenerate_edges_.push_back(edge);
            continue;
        }
        const auto delta = Detail::Position(mesh, u) - Detail::Position(mesh, v);
        if (!(glm::dot(delta, delta) > squared)) {
            report.degenerate_edges_.push_back(edge);
        }
    }
    report.watertight_ = mesh.FacesCount() && report.manifold_ && report.open_halfedges_.empty();

    /*
     * Damaged input cannot safely use an ordinary circulator. A malformed
     * two-sided face must stay visible even if all other rings are valid.
     */
    std::vector<Vertex>   ring;
    std::vector<Halfedge> sides;
    for (auto face : mesh.Faces()) {
        ring.clear();
        if (Surface::Detail::ReadRing(mesh, face, sides)) {
            for (auto side : sides) {
                ring.push_back(mesh.ToVertex(side));
            }
        }
        if (Detail::Degenerate(mesh, ring, report)) {
            report.degenerate_faces_.push_back(face);
        }
    }
    report.complete_ =
        Collect(mesh, report.manifold_, report.intersections_, report.unresolved_faces_) !=
        IntersectionStatus::INCOMPLETE;
    if (report.watertight_ && report.complete_ && report.intersections_.empty()) {
        Detail::CheckShells(mesh, report);
    }
    return report;
}

}
