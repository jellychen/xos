/**
 * @file op-bridge-loops.cc
 * @brief Joins oriented rims without splitting existing edges or sharing a support edge.
 */

#include "op.h"

#include "surface/algorithms/normals.h"
#include "surface/algorithms/subdivision-charts.h"
#include "surface/scoped-recycler.h"
#include "surface/topology-exception.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace XOS::TS::Surface::EdgeOps {

namespace {

/**
 * @brief Follows one simple boundary cycle of an already inspected mesh.
 * @param mesh Source whose boundary representatives are valid.
 * @param start First outgoing boundary halfedge.
 * @param reverse Walk against the direction of the second unoccupied rim.
 * @return Ordered boundary sides with their origin vertices as samples.
 */
std::vector<Halfedge> CollectLoop(const Mesh& mesh, Halfedge start, bool reverse) {
    std::vector<Halfedge> result;
    auto                  side = start;
    do {
        if (!mesh.Available(side) || !mesh.IsBoundary(side) ||
            !mesh.Available(mesh.OppositeHalfedge(side)) ||
            mesh.IsBoundary(mesh.OppositeHalfedge(side)) ||
            !mesh.Available(mesh.NextHalfedge(side)) || !mesh.Available(mesh.PrevHalfedge(side)) ||
            mesh.PrevHalfedge(mesh.NextHalfedge(side)) != side ||
            mesh.FromVertex(mesh.NextHalfedge(side)) != mesh.ToVertex(side) ||
            result.size() >= mesh.HalfedgesCount()) {
            return {};
        }
        result.push_back(side);
        side = reverse ? mesh.PrevHalfedge(side) : mesh.NextHalfedge(side);
    } while (side != start);
    return result;
}

/**
 * @brief Distributes repeated samples of the shorter rim evenly around the full strip.
 * @param sides Rim in traversal order, optionally rotated at the selected anchor.
 * @param width Number of columns on the longer rim.
 * @return One boundary side for each column with cyclic nearest-index rounding.
 */
std::vector<Halfedge> MatchLoop(const std::vector<Halfedge>& sides, size_t width) {
    /*
     * Carrying the rounding remainder avoids an index product on 64-bit meshes.
     * At least one rim advances on every step, including the wrap back to zero.
     */
    std::vector<Halfedge> result;
    result.reserve(width);
    size_t index = 0, remainder = width / 2;
    for (size_t i = 0; i < width; ++i) {
        result.push_back(sides[index == sides.size() ? 0 : index]);
        if (remainder >= width - sides.size()) {
            ++index;
            remainder -= width - sides.size();
        } else {
            remainder += sides.size();
        }
    }
    return result;
}

/**
 * @brief Caches optional attribute columns on one unpublished version for the entire strip.
 */
struct BridgeAttributes {
    /**
     * @brief Vertex parameterization, model UV coordinates, color, mask and rest positions.
     */
    Detail::SubdivisionCharts charts_;
    VertexProperty<glm::vec3> color_;
    VertexProperty<float>     mask_;
    VertexProperty<Point>     base_;

    /**
     * @brief Borrows existing columns without attaching new ones to the input mesh.
     * @param mesh Candidate owning the columns until publication.
     */
    explicit BridgeAttributes(Mesh& mesh)
        : charts_(mesh),
          color_(mesh.GetVertexProperty<glm::vec3>("v:topo:color")),
          mask_(mesh.GetVertexProperty<float>("v:sculpt:mask")),
          base_(mesh.GetVertexProperty<Point>("v:sculpt:base")) {
    }

    /**
     * @brief Interpolates continuous data while assigning discrete tags from the nearer rim.
     * @param mesh Unpublished working surface.
     * @param a First endpoint of the column.
     * @param b Second endpoint of the column.
     * @param t Fraction of the distance between the two endpoints.
     * @return Newly allocated interior vertex.
     */
    Vertex AddSample(Mesh& mesh, Vertex a, Vertex b, double t) {
        const auto& from = mesh.GetPosition(a);
        const auto& to   = mesh.GetPosition(b);
        Point       position;
        for (int axis = 0; axis < 3; ++axis) {
            position[axis] = Scalar(std::lerp(double(from[axis]), double(to[axis]), t));
        }
        const Vertex sample = mesh.AddVertex(position);
        const float  weight = static_cast<float>(t);
        mesh.CopyVertexCustomProperties(t <= 0.5 ? a : b, sample);
        charts_.Interpolate(a, b, sample, weight);
        if (color_) {
            color_.Set(sample, glm::mix(color_[a], color_[b], weight));
        }
        if (mask_) {
            mask_.Set(sample, std::lerp(mask_[a], mask_[b], weight));
        }
        if (base_) {
            base_.Set(sample, Mix(base_[a], base_[b], weight));
        }
        return sample;
    }

    /**
     * @brief Reads the adjacent face on each rim so UV seams retain separate corner values.
     * @param mesh Candidate containing both unchanged source faces.
     * @param side New side ending at the interpolated sample.
     * @param a Original interior side ending at the first endpoint.
     * @param b Original interior side ending at the second endpoint.
     * @param weight Fraction along this column.
     */
    void SetCorner(Mesh& mesh, Halfedge side, Halfedge a, Halfedge b, float weight) {
        mesh.CopyHalfedgeCustomProperties(weight <= 0.5f ? a : b, side);
        charts_.Interpolate(a, b, side, weight);
    }
};

/**
 * @brief Builds one row at a time while preserving the two original vertex rings.
 * @param mesh Private snapshot with capacity for all inserted elements.
 * @param lower First boundary sampled at every column.
 * @param upper Oppositely walked second boundary with the starting offset applied.
 * @param segments Number of strips including the last strip touching the second rim.
 * @param created Optional private accumulator for the newly added face handles.
 * @return False for invalid attribute channels or a column reusing an existing connection.
 * @throws TopologyException If the halfedge builder cannot link a patch.
 */
bool BuildStrip(
    Mesh&                        mesh,
    const std::vector<Halfedge>& lower,
    const std::vector<Halfedge>& upper,
    size_t                       segments,
    std::vector<Face>*           created) {
    const size_t     width = lower.size();
    BridgeAttributes attributes(mesh);
    if (!attributes.charts_.Valid(mesh)) {
        return false;
    }
    std::vector<Vertex> previous(width), current(width), loop;
    loop.reserve(4);
    for (size_t i = 0; i < width; ++i) {
        const auto a = mesh.FromVertex(lower[i]), b = mesh.FromVertex(upper[i]);
        if (mesh.FindHalfedge(a, b).IsValid() || a == b) {
            return false;
        }
        previous[i] = a;
    }

    /*
     * Only the first and last rows can contain repeated handles. Suppress the
     * missing edge at such a step instead of creating a support edge or a slit.
     */
    for (size_t row = 1; row <= segments; ++row) {
        const double fraction = double(row) / segments;
        const float  from = float(double(row - 1) / segments), to = float(fraction);
        for (size_t i = 0; i < width; ++i) {
            const auto b = mesh.FromVertex(upper[i]);
            current[i]   = row == segments
                               ? b
                               : attributes.AddSample(mesh, mesh.FromVertex(lower[i]), b, fraction);
        }
        for (size_t i = 0; i < width; ++i) {
            const size_t j = i + 1 == width ? 0 : i + 1;
            loop.clear();
            loop.push_back(previous[i]);
            if (previous[i] != previous[j]) {
                loop.push_back(previous[j]);
            }
            loop.push_back(current[j]);
            if (current[i] != current[j]) {
                loop.push_back(current[i]);
            }

            /*
             * The occupied halfedges on the original surface do not change.
             * Use the face adjoining this exact edge, even at a UV seam.
             */
            const auto a         = mesh.OppositeHalfedge(lower[i]);
            const auto b         = mesh.OppositeHalfedge(upper[j]);
            const auto nextA     = lower[i] == lower[j] ? a : mesh.PrevHalfedge(a);
            const auto previousB = upper[i] == upper[j] ? b : mesh.PrevHalfedge(b);
            const auto face      = mesh.AddFace(loop);
            mesh.CopyFaceCustomProperties(mesh.GetFace(row <= (segments + 1) / 2 ? a : b), face);

            auto side = mesh.GetHalfedge(face);
            attributes.SetCorner(mesh, side, a, previousB, from);
            if (previous[i] != previous[j]) {
                side = mesh.NextHalfedge(side);
                attributes.SetCorner(mesh, side, nextA, b, from);
            }
            side = mesh.NextHalfedge(side);
            attributes.SetCorner(mesh, side, nextA, b, to);
            if (current[i] != current[j]) {
                side = mesh.NextHalfedge(side);
                attributes.SetCorner(mesh, side, a, previousB, to);
            }
            if (created) {
                created->push_back(face);
            }
        }
        previous.swap(current);
    }
    return true;
}

}

/**
 * @brief Builds a bridge on a private branch and checks the full result before publication.
 * @param first Boundary halfedge at the first anchor.
 * @param second Boundary halfedge at the second anchor.
 * @param options Sampling, offset and closure constraints.
 * @param created Optional row-major output, untouched on failure.
 * @return True only after the new manifold and face selection are published.
 */
bool OP::BridgeLoops(
    Halfedge             first,
    Halfedge             second,
    const BridgeOptions& options,
    std::vector<Face>*   created) {
    if (!mesh_->Available(first) || !mesh_->Available(second) || !mesh_->IsBoundary(first) ||
        !mesh_->IsBoundary(second) || first == second) {
        return false;
    }
    const auto lower = CollectLoop(*mesh_, first, false);
    if (std::find(lower.begin(), lower.end(), second) != lower.end()) {
        return false;
    }
    auto upper = CollectLoop(*mesh_, second, true);
    if (lower.size() < 3 || upper.size() < 3) {
        return false;
    }

    /*
     * Each column adds one edge per segment and one per interior ring.
     * Check the tightest handle limit before multiplying any allocation sizes.
     */
    const size_t     width  = std::max(lower.size(), upper.size());
    const size_t     rings  = options.subdivisions_;
    constexpr size_t kLimit = std::min<uintmax_t>(kMaxIndex, SIZE_MAX) - 1;
    if (rings == std::numeric_limits<uint32_t>::max() ||
        (kLimit / 2 - mesh_->EdgesSize()) / width <= 2 * rings ||
        (kLimit - mesh_->VerticesSize()) / width < rings ||
        (kLimit - mesh_->FacesSize()) / width <= rings) {
        return false;
    }

    /*
     * Normalize signed steps before advancing an iterator. In particular, the
     * smallest negative step must not be negated in its original integer type.
     */
    const auto count  = static_cast<int64_t>(upper.size());
    const auto offset = int64_t(options.spin_steps_) % count;
    std::rotate(upper.begin(), upper.begin() + (offset < 0 ? count + offset : offset), upper.end());

    const Detail::ScopedRecycler scope;
    auto                         candidate = mesh_->MakeSnapshot();
    const size_t                 vertices  = mesh_->VerticesSize() + rings * width;
    const size_t                 edges     = mesh_->EdgesSize() + (2 * rings + 1) * width;
    const size_t                 faces     = mesh_->FacesSize() + (rings + 1) * width;
    candidate->reserve(vertices, edges, faces);
    std::vector<Face> added;
    if (created) {
        added.reserve((rings + 1) * width);
    }
    try {
        if (!BuildStrip(
                *candidate,
                MatchLoop(lower, width),
                MatchLoop(upper, width),
                rings + 1,
                created ? &added : nullptr)) {
            return false;
        }
    } catch (const TopologyException&) {
        return false;
    }

    /*
     * The expected slot counts also detect accidental reuse of a rail or a
     * boundary edge. Only traverse normal fans after checking connectivity.
     */
    if (candidate->VerticesSize() != vertices || candidate->EdgesSize() != edges ||
        candidate->FacesSize() != faces) {
        return false;
    }
    /*
     * A bridge consumes both complete rims. Only an explicit request for
     * closure of all components needs to account for other boundary loops.
     */
    if (options.require_closed_) {
        for (auto v : candidate->Vertices()) {
            if (candidate->IsBoundary(v)) {
                return false;
            }
        }
    }
    if (candidate->GetVertexProperty<Normal>("v:normal")) {
        VertexNormals(*candidate);
    } else if (candidate->GetFaceProperty<Normal>("f:normal")) {
        FaceNormals(*candidate);
    }
    *mesh_ = *candidate;
    if (created) {
        created->swap(added);
    }
    return true;
}

}
