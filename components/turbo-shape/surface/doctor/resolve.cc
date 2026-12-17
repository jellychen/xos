/**
 * @file resolve.cc
 * @brief Separates solid unions from repairs within one folded boundary.
 */

#include "repair.h"

#include "geometry.h"
#include "shells.h"
#include "surface/algorithms/intersections.h"
#include "surface/scoped-recycler.h"

#include <algorithm>
#include <map>

namespace XOS::TS::Surface::Doctor::Detail {

namespace {

/**
 * @brief Measures the displacement of a spike relative to the local one-ring edge scale.
 * @param mesh Unchanged geometry shared by all regions in this pass.
 * @param vertex Candidate vertex inside a contact selection.
 * @param target Receives the uniform Laplacian target.
 * @return Dimensionless displacement score.
 */
double Spike(const Mesh& mesh, Vertex vertex, glm::dvec3& target) {
    const auto p = Position(mesh, vertex);
    glm::dvec3 sum(0);
    double     squared = 0;
    size_t     count   = 0;
    for (auto other : mesh.Vertices(vertex)) {
        const auto edge = Position(mesh, other) - p;
        sum += edge;
        squared += glm::dot(edge, edge);
        ++count;
    }
    target = p + sum / double(count);
    return glm::dot(sum, sum) / (squared * count);
}

/**
 * @brief Reclassifies a local edit before resolving any independent shell intersections.
 * @param mesh Candidate with all local edits applied.
 * @param options Repair tolerances.
 * @param mixed Whether contacts between distinct components are expected.
 * @return True for an audited local edit or a completely reconstructed candidate.
 */
bool Finish(Mesh& mesh, const Options& options, bool mixed) {
    if (!mixed) {
        return IsManifoldWithoutIntersections(mesh, true);
    }
    const auto current = Inspect(mesh, options);
    if (!current.watertight_ || !current.complete_ || !current.degenerate_faces_.empty() ||
        !current.degenerate_edges_.empty()) {
        return false;
    }
    if (current.intersections_.empty()) {
        return true;
    }
    return ReconstructExterior(mesh, current, Shells(mesh));
}

/**
 * @brief Restricts relaxation to a local extremum in each connected contact selection.
 * @param mesh Closed version to repair.
 * @param report Known contacts on this version.
 * @param options Limits for the residual patch reconstruction.
 * @param mixed Whether disconnected shell crossings must also be reconstructed.
 * @return False when none of the bounded, independently checked edits removes all contacts.
 */
bool Unfold(Mesh& mesh, const Report& report, const Options& options, bool mixed) {
    std::map<Vertex, glm::dvec3> moves;
    for (const auto& group : report.intersections_) {
        double     best = 0;
        Vertex     selected;
        glm::dvec3 goal(0);
        for (auto face : group.faces_) {
            for (auto v : mesh.Vertices(face)) {
                glm::dvec3   target;
                const double score = Spike(mesh, v, target);
                if (score > best) {
                    best     = score;
                    selected = v;
                    goal     = target;
                }
            }
        }
        if (!selected.IsValid()) {
            return false;
        }
        moves.emplace(selected, goal);
    }

    /*
     * Evaluate all disjoint patches together. Moving vertices sequentially
     * would bias the result towards the iteration order of the contact tree.
     */
    for (double weight : {1.0, 0.75, 0.5}) {
        auto trial = mesh.MakeSnapshot();
        for (const auto& [v, target] : moves) {
            const auto p = glm::mix(Position(mesh, v), target, weight);
            trial->SetPosition(v, Point(p.x, p.y, p.z));
        }
        if (Finish(*trial, options, mixed)) {
            mesh = *trial;
            return true;
        }
    }

    /*
     * Limit excision to disjoint triangular fans. Each removed center must
     * yield exactly one rim with all of its neighbors still present.
     */
    const Surface::Detail::ScopedRecycler scope;
    auto                                  patch    = mesh.MakeSnapshot();
    size_t                                expected = 0;
    for (const auto& move : moves) {
        const auto v = move.first;
        if (!patch->Available(v) || patch->IsBoundary(v)) {
            return false;
        }
        for (auto h : patch->Halfedges(v)) {
            if (patch->IsBoundary(patch->ToVertex(h)) ||
                patch->NextHalfedge(patch->NextHalfedge(h)) != patch->PrevHalfedge(h)) {
                return false;
            }
            ++expected;
        }
        patch->DeleteVertex(v);
    }
    if (patch->VerticesCount() + moves.size() != mesh.VerticesCount() ||
        !patch->IsManifoldSurface()) {
        return false;
    }
    const auto open = Inspect(*patch, options);
    if (open.open_halfedges_.size() != expected || !Seal(*patch, open, options) ||
        !Finish(*patch, options, mixed)) {
        return false;
    }
    mesh = *patch;
    return true;
}

}

/**
 * @brief Selects a repair according to topological ownership of the intersecting faces.
 * @param mesh Private closed candidate.
 * @param report Verified incident face pairs.
 * @param options User patch budget.
 * @return True for a candidate ready for the final independent audit.
 */
bool Resolve(Mesh& mesh, const Report& report, const Options& options) {
    const Shells shells(mesh);
    Report       local;
    bool         crossing = false;
    for (const auto& group : report.intersections_) {
        IntersectionGroup self;
        for (const auto& [a, b] : group.pairs_) {
            if (shells.labels_[a.Index()] != shells.labels_[b.Index()]) {
                crossing = true;
            } else {
                self.faces_.push_back(a);
                self.faces_.push_back(b);
            }
        }
        if (!self.faces_.empty()) {
            auto& faces = self.faces_;
            std::sort(faces.begin(), faces.end());
            faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
            local.intersections_.push_back(std::move(self));
        }
    }
    if (!local.intersections_.empty()) {
        return Unfold(mesh, local, options, crossing);
    }
    return crossing && ReconstructExterior(mesh, report, shells);
}

}
