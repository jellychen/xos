/**
 * @file weighted-subdivision.cc
 * @brief Transactional crease editing and guarded publication of complete refinement levels.
 */

#include "weighted-subdivision.h"

#include "surface/doctor/subdivision-folds.h"
#include "subdivision-stencils.h"
#include "surface/algorithms/normals.h"
#include "surface/algorithms/subdivision-charts.h"
#include "surface/doctor/doctor.h"
#include "surface/scoped-recycler.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace XOS::TS::Surface::FaceOps {

namespace {

/**
 * @brief Checks a complete selection before borrowing columns or changing the mesh.
 * @param mesh Current owner of the selected elements.
 * @param selection Nonempty range of live handles.
 * @param sharpness Requested crease value in levels.
 * @return True for a writable selection.
 */
template <class Element>
bool ValidSelection(const Mesh& mesh, std::span<const Element> selection, Scalar sharpness) {
    return Detail::ValidSharpness(sharpness) && !selection.empty() &&
           std::all_of(
               selection.begin(), selection.end(), [&](auto item) { return mesh.Available(item); });
}

/**
 * @brief Rejects malformed crease properties before evaluating the first stencil.
 * @param mesh Current cage, including optional legacy feature columns.
 * @return True for absent or correctly typed columns with supported sharpness values.
 */
bool ValidChannels(const Mesh& mesh) {
    const auto edges    = mesh.GetEdgeProperty<Scalar>("e:crease");
    const auto vertices = mesh.GetVertexProperty<Scalar>("v:crease");
    if ((mesh.HasEdgeProperty("e:crease") && !edges) ||
        (mesh.HasVertexProperty("v:crease") && !vertices) ||
        (mesh.HasEdgeProperty("e:feature") && !mesh.GetEdgeProperty<bool>("e:feature")) ||
        (mesh.HasVertexProperty("v:feature") && !mesh.GetVertexProperty<bool>("v:feature")) ||
        (mesh.HasVertexProperty("v:normal") && !mesh.GetVertexProperty<Normal>("v:normal")) ||
        (mesh.HasFaceProperty("f:normal") && !mesh.GetFaceProperty<Normal>("f:normal"))) {
        return false;
    }

    if (edges) {
        for (auto edge : mesh.Edges()) {
            if (!Detail::ValidSharpness(edges[edge])) {
                return false;
            }
        }
    }
    if (vertices) {
        for (auto vertex : mesh.Vertices()) {
            if (!Detail::ValidSharpness(vertices[vertex])) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Projects exact live counts and retains the space occupied by deleted slots.
 * @param mesh Source version without slot recycling.
 * @param options Requested level count and optional face budget.
 * @param corners Number of source corners, one child quad per corner.
 * @return Whether all levels fit the requested budget and the configured handle width.
 */
bool Fits(const Mesh& mesh, const SubdivisionOptions& options, size_t corners) {
    constexpr size_t kLimit      = kMaxIndex - 1;
    const size_t     maxVertices = kLimit - (mesh.VerticesSize() - mesh.VerticesCount());
    const size_t     maxEdges    = kLimit / 2 - (mesh.EdgesSize() - mesh.EdgesCount());
    const size_t     maxFaces    = kLimit - (mesh.FacesSize() - mesh.FacesCount());
    size_t           vertices    = mesh.VerticesCount();
    size_t           edges       = mesh.EdgesCount();
    size_t           faces       = mesh.FacesCount();
    for (int i = 0; i < options.levels_; ++i) {
        if (corners > maxFaces || (options.max_faces_ && corners > options.max_faces_) ||
            edges > maxVertices - vertices || faces > maxVertices - vertices - edges ||
            corners > maxEdges || edges > (maxEdges - corners) / 2) {
            return false;
        }
        vertices += edges + faces;
        edges = 2 * edges + corners;
        faces = corners;

        /*
         * In a manifold cage each edge contributes at most two corners. The edge
         * capacity check above also bounds four times the new quad count.
         */
        corners = 4 * faces;
    }
    return true;
}

}

/**
 * @brief Writes edges on a temporary property directory so a failed write leaves no partial crease.
 * @param mesh Current cage.
 * @param edges Borrowed edge selection.
 * @param sharpness Uniform weight for all selected edges.
 * @return Whether the selection was accepted.
 */
bool WeightedSubdivision::SetSharpness(Mesh& mesh, std::span<const Edge> edges, Scalar sharpness) {
    if (!ValidSelection(mesh, edges, sharpness) ||
        (mesh.HasEdgeProperty("e:crease") && !mesh.GetEdgeProperty<Scalar>("e:crease"))) {
        return false;
    }
    auto work    = mesh.MakeSnapshot();
    auto weights = work->EnsureEdgeProperty<Scalar>("e:crease", 0);
    for (auto edge : edges) {
        weights.Set(edge, sharpness);
    }
    mesh = *work;
    return true;
}

/**
 * @brief Records a corner crease on the selected vertices only.
 * @param mesh Current cage.
 * @param vertices Borrowed vertex selection.
 * @param sharpness Uniform weight for all selected vertices.
 * @return Whether the selection was accepted.
 */
bool WeightedSubdivision::SetSharpness(
    Mesh&                   mesh,
    std::span<const Vertex> vertices,
    Scalar                  sharpness) {
    if (!ValidSelection(mesh, vertices, sharpness) ||
        (mesh.HasVertexProperty("v:crease") && !mesh.GetVertexProperty<Scalar>("v:crease"))) {
        return false;
    }
    auto work    = mesh.MakeSnapshot();
    auto weights = work->EnsureVertexProperty<Scalar>("v:crease", 0);
    for (auto vertex : vertices) {
        weights.Set(vertex, sharpness);
    }
    mesh = *work;
    return true;
}

/**
 * @brief Visits each selected face once and excludes edges internal to the patch.
 * @param mesh Current cage.
 * @param faces Face handles, possibly repeated or disconnected.
 * @param sharpness Weight on the outer and inner perimeters.
 * @return True if at least one boundary edge was found and weighted.
 */
bool WeightedSubdivision::SetRimSharpness(
    Mesh&                 mesh,
    std::span<const Face> faces,
    Scalar                sharpness) {
    if (!ValidSelection(mesh, faces, sharpness)) {
        return false;
    }
    std::vector<uint8_t> selected(mesh.FacesSize());
    for (auto face : faces) {
        selected[face.Index()] = 1;
    }

    /*
     * Keep visited faces marked so a later neighbor still recognizes the shared edge.
     */
    std::vector<Edge> rim;
    for (auto face : faces) {
        if (selected[face.Index()] == 2) {
            continue;
        }
        selected[face.Index()] = 2;
        for (auto side : mesh.Halfedges(face)) {
            const auto other = mesh.GetFace(mesh.OppositeHalfedge(side));
            if (!other.IsValid() || !selected[other.Index()]) {
                rim.push_back(mesh.GetEdge(side));
            }
        }
    }
    return SetSharpness(mesh, rim, sharpness);
}

/**
 * @brief Refines a control cage with optional geometry diagnostics at each level.
 * @param mesh Cage retained by the caller.
 * @param options Requested level count and acceptance policy.
 * @param report Optional rejection diagnostics.
 * @return Private refined mesh, or null if any level failed.
 */
std::shared_ptr<Mesh> WeightedSubdivision::Preview(
    const Mesh&               mesh,
    const SubdivisionOptions& options,
    SubdivisionReport*        report) {
    Doctor::Report audit;
    const auto     reject = [&](SubdivisionError error, int level = 0) -> std::shared_ptr<Mesh> {
        if (report) {
            *report = {error, level, audit.unresolved_faces_.size(), audit.intersections_.size()};
        }
        return {};
    };
    if (options.levels_ < 1 || (options.boundary_ != SubdivisionBoundary::SMOOTH &&
                                options.boundary_ != SubdivisionBoundary::KEEP_CORNERS &&
                                options.boundary_ != SubdivisionBoundary::FIXED)) {
        return reject(SubdivisionError::OPTIONS);
    }
    if (!ValidChannels(mesh)) {
        return reject(SubdivisionError::ATTRIBUTE);
    }

    const bool diagnose = options.prevent_folds_ || options.inspect_geometry_;
    if (!mesh.FacesCount() || (diagnose && !Doctor::InspectSubdivision(mesh, audit))) {
        return reject(SubdivisionError::GEOMETRY);
    }
    size_t openings = 0;
    for (auto side : mesh.Halfedges()) {
        openings += mesh.IsBoundary(side);
    }
    if (options.require_closed_ && openings) {
        return reject(SubdivisionError::GEOMETRY);
    }
    size_t corners = 2 * mesh.EdgesCount() - openings;
    if (!Fits(mesh, options, corners)) {
        return reject(SubdivisionError::CAPACITY);
    }

    /*
     * The parent remains read-only during stencil evaluation. Release it as soon as
     * its child owns every transferred attribute, retaining at most two live levels.
     */
    Detail::ScopedRecycler scope;
    std::shared_ptr<Mesh>  result;
    if (!options.uv_.Empty()) {
        result = mesh.MakeSnapshot();
        if (!SetSubdivisionUV(*result, options.uv_, options.uv_layer_)) {
            return reject(SubdivisionError::UV);
        }
    }
    const Mesh& controls = result ? *result : mesh;
    if (!Detail::SubdivisionCharts(controls).Valid(controls)) {
        return reject(SubdivisionError::UV);
    }
    SubdivisionReport summary;
    for (int level = 0; level < options.levels_; ++level) {
        const auto& parent = result ? *result : mesh;
        auto        child  = Detail::RefineCage(parent, options.boundary_, corners);
        openings *= 2;
        if (child->FacesCount() != corners) {
            return reject(SubdivisionError::GEOMETRY, level + 1);
        }
        if (diagnose) {
            const bool clean = Doctor::InspectSubdivision(*child, audit);
            if (audit.open_halfedges_.size() != openings ||
                (!clean && (!options.prevent_folds_ ||
                            !Doctor::PreventFolds(parent, *child, audit, summary)))) {
                return reject(SubdivisionError::GEOMETRY, level + 1);
            }
        }
        result = std::move(child);
        corners *= 4;
    }

    if (result->GetVertexProperty<Normal>("v:normal")) {
        VertexNormals(*result);
    } else if (result->GetFaceProperty<Normal>("f:normal")) {
        FaceNormals(*result);
    }
    if (report) {
        *report = summary;
    }
    return result;
}

/**
 * @brief Replaces the active mesh only after the full preview succeeded.
 * @param mesh Active mesh.
 * @param options Requested levels, boundary policy and limits.
 * @param report Optional rejection diagnostics.
 * @return True after publication.
 */
bool WeightedSubdivision::Apply(
    Mesh&                     mesh,
    const SubdivisionOptions& options,
    SubdivisionReport*        report) {
    const auto result = Preview(mesh, options, report);
    if (!result) {
        return false;
    }
    mesh = *result;
    return true;
}

}
