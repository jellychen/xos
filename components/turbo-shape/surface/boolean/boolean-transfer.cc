/**
 * @file boolean-transfer.cc
 * @brief Matches retained vertices, subedges and face corners to their authored attributes.
 */

#include "boolean-transfer.h"

#include "boolean-charts.h"
#include "surface/algorithms/normals.h"
#include "surface/algorithms/subdivision-charts.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace XOS::TS::Surface::Detail {

namespace {

/**
 * @brief Finds a column by name without exposing ownership outside the transfer.
 * @param columns Property directory of a private candidate.
 * @param name Exact column name in this element domain.
 * @return Borrowed column or null.
 */
BasePropertyArray* Find(PropertyContainer& columns, const std::string& name) {
    for (const auto& column : columns.Arrays()) {
        if (column->Name() == name) {
            return column.get();
        }
    }
    return nullptr;
}

/**
 * @brief Copies one operand into its slots of a combined property schema.
 * @param source Original columns of this element kind.
 * @param destination Candidate columns of the same kind.
 * @param slots Source index per target, with SIZE_MAX denoting a new or unrelated element.
 * @param builtins Number of topology columns already present on a fresh mesh.
 * @return False for mismatched value types or invalid source indices.
 */
bool Gather(
    const PropertyContainer& source,
    PropertyContainer&       destination,
    std::span<const size_t>  slots,
    size_t                   builtins) {
    const auto& columns = source.Arrays();
    for (size_t i = builtins; i < columns.size(); ++i) {
        const auto& column = columns[i];
        auto*       target = Find(destination, column->Name());
        if (!target) {
            /*
             * Preserve the authored default for new edges and unmatched
             * attributes. Dropping the clone's pages leaves its source intact.
             */
            auto copy = column->Clone();
            copy->resize(0);
            copy->resize(destination.size());
            target = copy.get();
            destination.Arrays().push_back(std::move(copy));
        }
        if (!target->CopyMapped(*column, slots)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Loads the original coordinates used by the clipping engine.
 * @param source Mesh supplying an incident side.
 * @param h Incoming halfedge.
 * @return Original position at the end of the edge.
 */
glm::dvec3 Position(const Mesh& source, Halfedge h) {
    const auto& p = source.ToVertexPosition(h);
    return {p[0], p[1], p[2]};
}

/**
 * @brief Tests whether a fragment endpoint lies on an original edge.
 * @param p Unrounded clipping position.
 * @param a Start of the source edge.
 * @param d Directed edge vector.
 * @param lengthSquared Positive squared length of the edge.
 * @return True for an endpoint or an interior sample on this segment.
 */
bool OnEdge(glm::dvec3 p, glm::dvec3 a, glm::dvec3 d, double lengthSquared) {
    const auto t     = std::clamp(glm::dot(p - a, d) / lengthSquared, 0., 1.);
    const auto delta = p - a - t * d;
    return glm::dot(delta, delta) <= 1e-20 * lengthSquared;
}

/**
 * @brief Maps only features present in the contributing polygon, excluding nearby unrelated faces.
 * @param source Original operand.
 * @param origin Local source polygon and winding for this fragment.
 * @param previous Matched source corner at the start of the incoming edge, if retained.
 * @param side Destination incoming halfedge.
 * @param output Rebuilt candidate.
 * @param points Unrounded coordinates aligned with output vertices.
 * @param vertices Vertex source slots when this domain has authored columns.
 * @param edges Edge source slots when this domain has authored columns.
 * @param corners Corner source slots, indexed by destination halfedge.
 * @return Exact source corner at the end of this edge or an invalid handle.
 */
Halfedge Match(
    const Mesh&                 source,
    const BooleanOrigin&        origin,
    Halfedge                    previous,
    Halfedge                    side,
    const Mesh&                 output,
    std::span<const glm::dvec3> points,
    std::span<size_t>           vertices,
    std::span<size_t>           edges,
    std::span<size_t>           corners) {
    const auto  vertex = output.ToVertex(side);
    const auto& p      = points[vertex.Index()];
    const auto& q      = points[output.FromVertex(side).Index()];
    const auto  edge   = output.GetEdge(side).Index();
    /*
     * A retained run follows the source halfedges in either winding.
     * Walk it once instead of rescanning a long cap for every corner.
     */
    if (previous.IsValid()) {
        const auto next =
            origin.reversed_ ? source.PrevHalfedge(previous) : source.NextHalfedge(previous);
        if (p == Position(source, next)) {
            if (!vertices.empty()) {
                vertices[vertex.Index()] = source.ToVertex(next).Index();
            }
            if (!edges.empty()) {
                edges[edge] = source.GetEdge(origin.reversed_ ? previous : next).Index();
            }
            corners[side.Index()] = next.Index();
            return next;
        }
    }

    Halfedge matched;
    for (auto h : source.Halfedges(Face(origin.face_))) {
        const auto b = Position(source, h);
        if (p == b) {
            if (!vertices.empty()) {
                vertices[vertex.Index()] = source.ToVertex(h).Index();
            }
            corners[side.Index()] = h.Index();
            matched               = h;
        }
        if (!edges.empty() && edges[edge] == SIZE_MAX) {
            const auto a       = Position(source, source.PrevHalfedge(h));
            const auto d       = b - a;
            const auto squared = glm::dot(d, d);
            if (OnEdge(p, a, d, squared) && OnEdge(q, a, d, squared)) {
                edges[edge] = source.GetEdge(h).Index();
            }
        }
        if (matched.IsValid() && (edges.empty() || edges[edge] != SIZE_MAX)) {
            break;
        }
    }
    return matched;
}

}

/**
 * @brief Rebuilds all custom domains before evaluating new chart samples and normal caches.
 * @param left Valid running solid.
 * @param right Valid clipping operand.
 * @param points Exact intersection coordinates.
 * @param origins Local face correspondence, before prefix composition.
 * @param output Checked candidate, discarded on failure.
 * @return True if every requested column can be represented.
 */
bool BooleanTransfer::Run(
    const Mesh&                    left,
    const Mesh&                    right,
    std::span<const glm::dvec3>    points,
    std::span<const BooleanOrigin> origins,
    Mesh&                          output) {
    const auto nv = output.vprops_.Arrays().size(), ne = output.eprops_.Arrays().size();
    const auto nh = output.hprops_.Arrays().size(), nf = output.fprops_.Arrays().size();

    /*
     * Visit the running solid last. On a coincident retained edge its
     * attributes have priority. Opposite corners always keep independent UVs.
     */
    for (const size_t side : {1u, 0u}) {
        const auto& source     = side ? right : left;
        const bool  vertexData = source.vprops_.Arrays().size() > nv;
        const bool  edgeData   = source.eprops_.Arrays().size() > ne;
        const bool  cornerData = source.hprops_.Arrays().size() > nh;
        const bool  faceData   = source.fprops_.Arrays().size() > nf;
        if (!vertexData && !edgeData && !cornerData && !faceData) {
            continue;
        }
        std::vector<size_t> faces(faceData ? output.FacesSize() : 0, SIZE_MAX);
        std::vector<size_t> vertices(vertexData ? output.VerticesSize() : 0, SIZE_MAX);
        std::vector<size_t> edges(edgeData ? output.EdgesSize() : 0, SIZE_MAX);
        const bool          match = vertexData || edgeData || cornerData;
        std::vector<size_t> corners(match ? output.HalfedgesSize() : 0, SIZE_MAX);
        for (auto f : output.Faces()) {
            const auto& origin = origins[f.Index()];
            if (origin.operand_ != side) {
                continue;
            }
            if (faceData) {
                faces[f.Index()] = origin.face_;
            }
            if (match) {
                /*
                 * Uncut polygons retain their initial halfedge. Seed the walk
                 * from the exact preceding corner when the endpoints agree.
                 * Clipped fragments still use the full edge-matching path.
                 */
                const auto first    = source.GetHalfedge(Face(origin.face_));
                auto       previous = origin.reversed_ ? first : source.PrevHalfedge(first);
                const auto from     = output.FromVertex(output.GetHalfedge(f));
                if (points[from.Index()] != Position(source, previous)) {
                    previous = Halfedge();
                }
                for (auto h : output.Halfedges(f)) {
                    previous = Match(
                        source, origin, previous, h, output, points, vertices, edges, corners);
                }
            }
        }
        if (!Gather(source.fprops_, output.fprops_, faces, nf) ||
            !Gather(source.eprops_, output.eprops_, edges, ne) ||
            !Gather(source.vprops_, output.vprops_, vertices, nv) ||
            !Gather(source.hprops_, output.hprops_, corners, nh) ||
            !TransferBooleanCharts(source, side, points, origins, corners, output)) {
            return false;
        }
    }
    return SubdivisionCharts(output).Valid(output) && RefreshNormalCaches(output);
}

}
