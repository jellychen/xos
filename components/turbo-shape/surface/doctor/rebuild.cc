/**
 * @file rebuild.cc
 * @brief Stitches opposite boundary edges and rebuilds only from usable oriented contours.
 */

#include "repair.h"

#include "geometry.h"
#include "sets.h"
#include "base/math/spatial/aabb/box-tree.h"
#include "surface/algorithms/contact-query.h"
#include "surface/scoped-recycler.h"

#include <algorithm>
#include <limits>
#include <unordered_map>

namespace XOS::TS::Surface::Doctor::Detail {

namespace {

using Splits = std::unordered_map<IndexType, std::vector<Halfedge>>;

/**
 * @brief Traces the shorter opposing segments of a seam with unequal sampling.
 * @param mesh Original unmodified surface.
 * @param side Long unoccupied halfedge.
 * @param start Opposing segment whose end is at the start of the long edge.
 * @param limit Squared distance tolerance.
 * @param inside Incoming sides ending at the intermediate vertices in traversal order.
 * @return Last segment of a complete, strictly monotone trace or an invalid handle.
 */
Halfedge Trace(
    const Mesh&            mesh,
    Halfedge               side,
    Halfedge               start,
    double                 limit,
    std::vector<Halfedge>& inside) {
    inside.clear();
    const auto   a = Position(mesh, mesh.FromVertex(side)), b = Position(mesh, mesh.ToVertex(side));
    const auto   edge     = b - a;
    const double square   = glm::dot(edge, edge);
    double       previous = 0;
    auto         h        = start;
    while (mesh.Available(h) && h != side && mesh.IsBoundary(h) &&
           inside.size() < mesh.HalfedgesCount()) {
        const auto point = Position(mesh, mesh.FromVertex(h));
        const auto delta = point - b;
        if (glm::dot(delta, delta) <= limit) {
            return inside.empty() ? Halfedge() : h;
        }
        const double t        = glm::dot(point - a, edge) / square;
        const auto   residual = point - a - t * edge;
        if (!(t > previous && t < 1) || glm::dot(residual, residual) > limit) {
            break;
        }
        previous = t;
        h        = mesh.PrevHalfedge(h);
        inside.push_back(h);
    }
    return {};
}

/**
 * @brief Replaces a collapsed triangle with a split on its longest surviving neighbor.
 * @param mesh Original face cycles.
 * @param report Degenerate face selection and scale.
 * @param splits Extra corners to insert on retained source sides.
 */
void Absorb(const Mesh& mesh, const Report& report, Splits& splits) {
    std::vector<Halfedge> sides;
    for (auto face : report.degenerate_faces_) {
        if (!Surface::Detail::ReadRing(mesh, face, sides) || sides.size() != 3) {
            continue;
        }
        Halfedge base;
        double   longest = 0;
        for (auto h : sides) {
            const auto d = Position(mesh, mesh.ToVertex(h)) -
                           Position(mesh, mesh.ToVertex(mesh.PrevHalfedge(h)));
            const double square = glm::dot(d, d);
            if (square <= report.length_ * report.length_) {
                base = Halfedge();
                break;
            }
            if (square > longest) {
                base    = h;
                longest = square;
            }
        }
        if (base.IsValid()) {
            const auto other = mesh.OppositeHalfedge(base);
            if (!mesh.IsBoundary(other)) {
                splits[other.Index()].push_back(mesh.NextHalfedge(base));
            }
        }
    }
}

/**
 * @brief Matches both endpoints in opposite order before any operation can cap a narrow seam.
 * @param mesh Original surface including open components.
 * @param openings All live unoccupied sides.
 * @param distance Maximum allowed endpoint separation.
 * @param vertices Vertex equivalence classes for the rebuild.
 * @param splits Additional retained vertices on a coarser opposing rim.
 * @return True when at least one mutually nearest pair was found.
 */
bool Stitch(
    const Mesh&                  mesh,
    const std::vector<Halfedge>& openings,
    double                       distance,
    Sets&                        vertices,
    Splits&                      splits) {
    if (openings.size() < 2) {
        return false;
    }
    using XOS::TS::Detail::Bounds;
    const size_t        count = openings.size();
    std::vector<Bounds> targets(count);
    for (size_t i = 0; i < count; ++i) {
        const auto end = mesh.ToVertex(openings[i]);
        if (!mesh.Available(end) || !mesh.Available(mesh.FromVertex(openings[i]))) {
            return false;
        }
        targets[i].Extend(Position(mesh, end));
    }

    /*
     * Index endpoints instead of complete segments. A long, thin slit may
     * contain thousands of collinear segments with overlapping bounding boxes.
     */
    XOS::TS::Detail::BoxTree tree;
    tree.BuildForOverlap(targets);
    const double        limit = distance * distance;
    std::vector<size_t> matches(count, count);
    for (size_t i = 0; i < count; ++i) {
        const auto h = openings[i];
        const auto a = Position(mesh, mesh.FromVertex(h)), b = targets[i].low_;
        Bounds     query;
        query.Extend(a);
        double best = std::numeric_limits<double>::infinity();
        tree.Overlap(query, distance, [&](uint32_t j) {
            const auto other = openings[j];
            if (i == j || mesh.OppositeHalfedge(h) == other) {
                return;
            }
            const auto c = Position(mesh, mesh.FromVertex(other)), d = targets[j].low_;
            if (glm::dot(b - a, d - c) >= 0) {
                return;
            }
            const double x = glm::dot(a - d, a - d), y = glm::dot(b - c, b - c);
            if (x > limit || y > limit) {
                return;
            }
            const double score = x + y;
            if (score == best) {
                matches[i] = count;
            } else if (score < best) {
                matches[i] = j;
                best       = score;
            }
        });
    }

    bool changed = false;
    for (size_t i = 0; i < count; ++i) {
        const auto j = matches[i];
        if (j <= i || j == count || matches[j] != i) {
            continue;
        }
        const auto a = openings[i], b = openings[j];
        vertices.Join(mesh.FromVertex(a).Index(), mesh.ToVertex(b).Index());
        vertices.Join(mesh.ToVertex(a).Index(), mesh.FromVertex(b).Index());
        changed = true;
    }

    /*
     * A T junction has no one-to-one partner. Accept a chain only if both
     * endpoints match and the entire trace stays inside the seam tolerance.
     */
    std::vector<Halfedge> inside, trace;
    for (size_t i = 0; i < count; ++i) {
        if (matches[i] != count) {
            continue;
        }
        const auto side = openings[i];
        const auto a    = Position(mesh, mesh.FromVertex(side));
        Bounds     query;
        query.Extend(a);
        Halfedge first, last;
        bool     ambiguous = false;
        tree.Overlap(query, distance, [&](uint32_t j) {
            const auto delta = targets[j].low_ - a;
            if (i == j || matches[j] != count || glm::dot(delta, delta) > limit) {
                return;
            }
            const auto end = Trace(mesh, side, openings[j], limit, inside);
            if (end.IsValid()) {
                ambiguous |= first.IsValid();
                first = openings[j];
                last  = end;
                trace = inside;
            }
        });
        if (first.IsValid() && !ambiguous) {
            vertices.Join(mesh.FromVertex(side).Index(), mesh.ToVertex(first).Index());
            vertices.Join(mesh.ToVertex(side).Index(), mesh.FromVertex(last).Index());
            std::reverse(trace.begin(), trace.end());
            splits.emplace(mesh.OppositeHalfedge(side).Index(), trace);
            changed = true;
        }
    }
    return changed;
}

/**
 * @brief Transfers discrete face and corner attributes from retained source elements.
 * @param mesh Candidate containing the old tombstones and the new active face.
 * @param original Source face in the original slot range.
 * @param result Newly constructed face.
 * @param sides Incoming original sides corresponding to each retained vertex.
 * @param reverse Whether the face was reversed for shell orientation.
 */
void Transfer(
    Mesh&                        mesh,
    Face                         original,
    Face                         result,
    const std::vector<Halfedge>& sides,
    bool                         reverse) {
    mesh.CopyFaceCustomProperties(original, result);
    auto side = mesh.GetHalfedge(result);
    for (size_t i = 0; i < sides.size(); ++i) {
        mesh.CopyHalfedgeCustomProperties(sides[i], side);
        const auto old = reverse ? sides[(i + sides.size() - 1) % sides.size()] : sides[i];
        mesh.CopyEdgeCustomProperties(mesh.GetEdge(old), mesh.GetEdge(side));
        side = mesh.NextHalfedge(side);
    }
}

}

/**
 * @brief Reconstructs the complex without traversing damaged vertex fans.
 * @param mesh Immutable version with the original property columns.
 * @param report Input diagnosis or a selection of inward-facing shells.
 * @param options User tolerances for matching open sides.
 * @return Checked manifold with retained columns, or null on an unsupported topology.
 * @throws TopologyException If a retained ring cannot be attached without a complex vertex.
 */
std::shared_ptr<Mesh> Rebuild(const Mesh& mesh, const Report& report, const Options& options) {
    if (report.watertight_ && report.degenerate_edges_.empty() &&
        report.degenerate_faces_.empty() && report.reversed_faces_.empty() &&
        report.unresolved_faces_.empty()) {
        return mesh.MakeSnapshot();
    }
    Sets vertices(mesh.VerticesSize());
    for (auto edge : report.degenerate_edges_) {
        const auto h = mesh.GetHalfedge(edge, 0);
        const auto a = mesh.FromVertex(h), b = mesh.ToVertex(h);
        if (!mesh.Available(a) || !mesh.Available(b)) {
            return {};
        }
        vertices.Join(a.Index(), b.Index());
    }

    /*
     * Match seams before deciding which residual loops need a face. Never
     * weld arbitrary nearby vertices of two already closed thin walls.
     */
    const double tolerance =
        options.stitch_distance_ > 0 ? options.stitch_distance_ : 4 * report.length_;
    Splits     splits;
    const bool stitched = Stitch(mesh, report.open_halfedges_, tolerance, vertices, splits);
    Absorb(mesh, report, splits);
    if (!stitched && report.manifold_ && report.degenerate_edges_.empty() &&
        report.degenerate_faces_.empty() && report.reversed_faces_.empty() &&
        report.unresolved_faces_.empty()) {
        return mesh.MakeSnapshot();
    }

    /*
     * Keep the original typed properties until every source handle has been
     * copied. A new recycler scope prevents reuse of a tombstone as a new slot.
     */
    auto result = mesh.MakeSnapshot();
    {
        const Surface::Detail::ScopedRecycler deleted;
        for (auto face : mesh.Faces()) {
            result->DeleteFaceUnchecked(face);
        }
        for (auto edge : mesh.Edges()) {
            result->DeleteEdgeUnchecked(edge);
        }
        for (auto v : mesh.Vertices()) {
            result->SetHalfedge(v, Halfedge());
        }
    }

    const Surface::Detail::ScopedRecycler fresh;
    std::vector<Vertex>                   ring;
    std::vector<Halfedge>                 source, corners;
    std::vector<IndexType>                stamp(mesh.VerticesSize(), kMaxIndex);
    std::vector<Vertex>                   discarded;
    for (auto face : mesh.Faces()) {
        if (!Surface::Detail::ReadRing(mesh, face, source)) {
            return {};
        }
        ring.clear();
        corners.clear();
        const auto append = [&](Halfedge side) {
            const Vertex v(vertices.Find(mesh.ToVertex(side).Index()));
            if (ring.empty() || ring.back() != v) {
                ring.push_back(v);
                corners.push_back(side);
            }
        };
        for (auto side : source) {
            if (!splits.empty()) {
                const auto it = splits.find(side.Index());
                if (it != splits.end()) {
                    for (auto extra : it->second) {
                        append(extra);
                    }
                }
            }
            append(side);
        }
        if (ring.size() > 1 && ring.front() == ring.back()) {
            ring.pop_back();
            corners.pop_back();
        }
        if (Degenerate(mesh, ring, report)) {
            discarded.insert(discarded.end(), ring.begin(), ring.end());
            continue;
        }
        for (auto vertex : ring) {
            if (stamp[vertex.Index()] == face.Index()) {
                return {};
            }
            stamp[vertex.Index()] = face.Index();
        }
        const bool reverse =
            std::binary_search(report.reversed_faces_.begin(), report.reversed_faces_.end(), face);
        if (reverse) {
            std::reverse(ring.begin(), ring.end());
            std::reverse(corners.begin(), corners.end());
        }
        const auto added = result->AddFace(ring);
        Transfer(*result, face, added, corners, reverse);
    }
    /*
     * Never report success by deleting a complete component below tolerance.
     * Every discarded ring must remain attached to a retained neighborhood.
     */
    for (auto v : discarded) {
        if (!result->GetHalfedge(v).IsValid()) {
            return {};
        }
    }
    for (auto v : mesh.Vertices()) {
        if (!result->GetHalfedge(v).IsValid()) {
            result->DeleteVertexUnchecked(v);
        }
    }
    if (!result->FacesCount()) {
        return {};
    }
    result->GarbageCollection();
    return result->IsManifoldSurface() ? result : nullptr;
}

/**
 * @brief Caps each residual simple boundary with its original corner ordering.
 * @param mesh Unpublished manifold whose open contours are disjoint.
 * @param report Boundary sides belonging to this candidate.
 * @param options Hole-size limit and seam tolerance.
 * @return True only when every contour was processed and no boundary remains.
 * @throws TopologyException If the halfedge builder cannot attach the cap.
 */
bool Seal(Mesh& mesh, const Report& report, const Options& options) {
    std::vector<Vertex>   ring;
    std::vector<Halfedge> corners;
    for (auto first : report.open_halfedges_) {
        if (!mesh.IsBoundary(first)) {
            continue;
        }
        ring.clear();
        corners.clear();
        auto h = first;
        do {
            ring.push_back(mesh.ToVertex(h));
            corners.push_back(mesh.PrevHalfedge(mesh.OppositeHalfedge(h)));
            h = mesh.NextHalfedge(h);
        } while (h != first);
        if ((options.max_hole_edges_ && ring.size() > options.max_hole_edges_) ||
            Degenerate(mesh, ring, report)) {
            return false;
        }

        /*
         * AddFace uses the existing free sides. Preserve rim edge labels
         * and read each new corner from its own occupied neighbor at UV seams.
         */
        const auto adjacent = mesh.GetFace(mesh.OppositeHalfedge(first));
        const auto cap      = mesh.AddFace(ring);
        mesh.CopyFaceCustomProperties(adjacent, cap);
        auto side = mesh.GetHalfedge(cap);
        for (auto corner : corners) {
            mesh.CopyHalfedgeCustomProperties(corner, side);
            side = mesh.NextHalfedge(side);
        }
    }
    return mesh.IsManifoldSurface(true);
}

}
