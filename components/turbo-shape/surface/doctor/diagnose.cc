/**
 * @file diagnose.cc
 * @brief Measures open boundaries, defects and connected regions of surface intersection.
 */

#include "doctor.h"

#include "geometry.h"
#include "inspect-index.h"
#include "sets.h"
#include "surface/algorithms/contact-query.h"
#include "base/math/spatial/triangle-contact.h"
#include "base/parallel/parallel.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace XOS::TS::Surface::Doctor {

namespace {

using Surface::Detail::FacePair;

/**
 * @brief Measures live edges and faces in independent physical slot ranges.
 * @param mesh Inspected input, possibly with invalid face cycles.
 * @param report Global topology result and tolerances, updated in slot order after joining.
 */
void MeasureElements(const Mesh& mesh, Report& report) {
    const double squared = report.length_ * report.length_;
    const auto   scan    = [&](size_t first, size_t end, Report& output) {
        const auto edgeEnd = std::min(end, mesh.EdgesSize());
        for (size_t i = first; i < edgeEnd; ++i) {
            const Edge edge(i);
            if (mesh.IsDeleted(edge)) {
                continue;
            }
            const auto a = mesh.GetHalfedge(edge, 0), b = mesh.GetHalfedge(edge, 1);
            if (mesh.IsBoundary(a)) {
                output.open_halfedges_.push_back(a);
            }
            if (mesh.IsBoundary(b)) {
                output.open_halfedges_.push_back(b);
            }
            const auto u = mesh.ToVertex(a), v = mesh.ToVertex(b);
            if (!report.manifold_ && (!mesh.Available(u) || !mesh.Available(v))) {
                output.degenerate_edges_.push_back(edge);
                continue;
            }
            const auto delta = Detail::Position(mesh, u) - Detail::Position(mesh, v);
            if (!(glm::dot(delta, delta) > squared)) {
                output.degenerate_edges_.push_back(edge);
            }
        }

        /*
         * Only verified face cycles may use the ordinary circulator. The
         * bounded path keeps malformed or two-sided faces visible in reports.
         */
        const auto            faceEnd = std::min(end, mesh.FacesSize());
        std::vector<Vertex>   ring;
        std::vector<Halfedge> sides;
        for (size_t i = first; i < faceEnd; ++i) {
            const Face face(i);
            if (mesh.IsDeleted(face)) {
                continue;
            }
            ring.clear();
            if (report.manifold_) {
                for (auto side : mesh.Halfedges(face)) {
                    ring.push_back(mesh.ToVertex(side));
                }
            } else if (Surface::Detail::ReadRing(mesh, face, sides)) {
                for (auto side : sides) {
                    ring.push_back(mesh.ToVertex(side));
                }
            }
            if (Detail::Degenerate(mesh, ring, report)) {
                output.degenerate_faces_.push_back(face);
            }
        }
    };

    constexpr size_t kBatch = 4096;
    const auto       slots  = std::max(mesh.EdgesSize(), mesh.FacesSize());
    if (slots < 2 * kBatch || Base::Concurrency() < 2) {
        scan(0, slots, report);
        return;
    }
    std::vector<Report> parts((slots + kBatch - 1) / kBatch);
    Base::ParallelFor(
        parts.size(), 1, [&](size_t i) { scan(i * kBatch, (i + 1) * kBatch, parts[i]); });
    const auto append = [](auto& target, const auto& values) {
        target.insert(target.end(), values.begin(), values.end());
    };
    for (const auto& part : parts) {
        append(report.open_halfedges_, part.open_halfedges_);
        append(report.degenerate_edges_, part.degenerate_edges_);
        append(report.degenerate_faces_, part.degenerate_faces_);
    }
}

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
 * @param index Optional contact hierarchy for this input version.
 * @param previous Optional index of a verified source, without pending mutations.
 * @return Completion and intersection status.
 */
IntersectionStatus Collect(
    const Mesh&                          mesh,
    bool                                 verified,
    std::vector<IntersectionGroup>&      groups,
    std::vector<Face>&                   unresolved,
    Surface::Detail::ContactIndex*       index    = nullptr,
    const Surface::Detail::ContactIndex* previous = nullptr) {
    groups.clear();
    unresolved.clear();
    std::vector<FacePair> pairs;
    if (Surface::Detail::ScanContacts(mesh, verified, &pairs, &unresolved, index, previous)) {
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
    return Detail::InspectWithIndex(mesh, options, nullptr);
}

/**
 * @brief Audits the input without repeating tessellation for a subsequent read-only query.
 * @param mesh Immutable surface.
 * @param options Model-space thresholds.
 * @param index Optional destination for the validated triangle index.
 * @param previous Optional source for reusing already checked triangle pairs.
 * @return Diagnostics for this version only.
 * @throws std::invalid_argument For negative or nonfinite thresholds.
 */
Report Detail::InspectWithIndex(
    const Mesh&                          mesh,
    const Options&                       options,
    Surface::Detail::ContactIndex*       index,
    const Surface::Detail::ContactIndex* previous) {
    if (index) {
        index->source_.reset();
    }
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

    MeasureElements(mesh, report);
    report.watertight_ = mesh.FacesCount() && report.manifold_ && report.open_halfedges_.empty();
    report.complete_   = Collect(
                           mesh,
                           report.manifold_,
                           report.intersections_,
                           report.unresolved_faces_,
                           index,
                           previous) != IntersectionStatus::INCOMPLETE;
    if (report.watertight_ && report.complete_ && report.intersections_.empty()) {
        Detail::CheckShells(mesh, report);
    }
    if (index && report.IsCleanSurface()) {
        index->source_         = mesh.MakeSnapshot();
        index->closed_         = report.IsClean();
        index->minimum_length_ = report.length_;
    }
    return report;
}

/**
 * @brief Tests changed-to-retained and changed-to-changed triangle pairs only.
 * @param mesh Version whose links still match the prepared surface.
 * @param index Hierarchy of the unedited faces, with retired patch entries skipped.
 * @param faces Sorted unique incident faces of all vertices updated by the caller.
 * @return True if the patch is fully tessellated and has no invalid contacts.
 */
bool Detail::CheckMovedFaces(
    const Mesh&                          mesh,
    const Surface::Detail::ContactIndex& index,
    std::span<const Face>                faces) {
    using namespace XOS::TS::Detail;
    std::vector<Surface::Detail::ContactTriangle> triangles;
    std::vector<Bounds>                           boxes;
    triangles.reserve(2 * faces.size());
    boxes.reserve(2 * faces.size());
    if (!Surface::Detail::ContactPatch(mesh, faces, {}, {}, triangles, boxes)) {
        return false;
    }
    const auto read = [&](Vertex v) { return Position(mesh, v); };
    for (size_t i = 0; i < triangles.size(); ++i) {
        bool valid = true;
        index.tree_.Overlap(boxes[i], 0, [&](size_t other) {
            const auto& original = index.triangles_[other];
            if (valid && !std::binary_search(faces.begin(), faces.end(), original.owner_)) {
                valid = !TriangleContact::InvalidContact(triangles[i], original, read);
            }
        });
        if (!valid) {
            return false;
        }
    }

    /*
     * A vertex fan typically has fewer triangles than a single BVH leaf.
     * Avoid constructing a second hierarchy for those small edits.
     */
    const auto hit = [&](size_t a, size_t b) {
        return TriangleContact::InvalidContact(triangles[a], triangles[b], read);
    };
    if (triangles.size() <= 24) {
        for (size_t i = 1; i < triangles.size(); ++i) {
            for (size_t j = 0; j < i; ++j) {
                if (boxes[i].Overlaps(boxes[j]) && hit(i, j)) {
                    return false;
                }
            }
        }
        return true;
    }
    BoxTree patch;
    patch.BuildForOverlap(boxes);
    for (size_t i = 0; i < patch.PairQueryCount(); ++i) {
        bool valid = true;
        patch.OverlapPairs(boxes, i, [&](size_t a, size_t b) { valid = valid && !hit(a, b); });
        if (!valid) {
            return false;
        }
    }
    return true;
}

}
