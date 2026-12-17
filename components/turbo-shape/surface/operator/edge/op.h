/**
 * @file op.h
 * @brief Op for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_OP_H
#define TS_SURFACE_OPERATOR_EDGE_OP_H

#include "bridge-options.h"

#include "base/require.h"
#include "base/containers/nonheap.h"
#include "base/math/matrix.h"
#include "base/math/vector.h"
#include "base/math/spatial/plane.h"
#include "base/math/spatial/line-segment-path.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::EdgeOps {

class OPRingcutContext;
class OPExtrusionContext;
class OPDriftContext;
class OPPulloutContext;

/**
 * @brief Applies edge editing operations to the active mesh.
 */
class OP final : public XOS::TS::Base::Nonheap {
public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this edge editing operation.
     * @param mesh Shared mesh handle passed by reference.
     */
    OP(std::shared_ptr<Mesh>& mesh);

    /**
     * @brief Joins two distinct oriented boundary cycles on a private version of the mesh.
     * @param first Outgoing boundary side at the first start vertex.
     * @param second Outgoing boundary side at the second start vertex, traversed in reverse.
     * @param options Intermediate rings, cyclic offset and final closure policy.
     * @param created Optional face list replaced in row order only after successful publication.
     * @return False for invalid rims, folded cells, illegal contacts or a failed manifold check.
     * @details Rim area vectors must agree after reversing the second traversal. The entire
     * candidate, including unrelated components, is checked before changing the live mesh.
     */
    [[nodiscard]] bool BridgeLoops(
        Halfedge             first,
        Halfedge             second,
        const BridgeOptions& options = {},
        std::vector<Face>*   created = nullptr);

    /**
     * @brief Computes the geometric center in model coordinates.
     * @param edge Edge to process.
     * @return Position in model coordinates.
     */
    glm::vec3 CalcCenter(const Edge edge) const;

    /**
     * @brief Computes the geometric center in model coordinates.
     * @param edges Edges participating in the operation.
     * @param count Number of entries to process.
     * @return Position in model coordinates.
     */
    glm::vec3 CalcCenter(const Edge* edges, size_t count) const;

    /**
     * @brief Computes normals from the incident geometry.
     * @param edge Edge to process.
     * @return Normal.
     */
    glm::vec3 CalcNormal(const Edge edge) const;

    /**
     * @brief Computes normals from the incident geometry.
     * @param edges Edges participating in the operation.
     * @param count Number of entries to process.
     * @return Normal.
     */
    glm::vec3 CalcNormal(const Edge* edges, size_t count) const;

    /**
     * @brief Applies the statistics all vertices operation to the current selection.
     * @param edges Edges participating in the operation.
     * @param count Number of entries to process.
     * @param vertices Vertex data in traversal order.
     * @return True if the requested operation succeeds.
     */
    bool StatisticsAllVertices(const Edge* edges, size_t count, std::vector<Vertex>& vertices)
        const;

    /**
     * @brief Removes the selected patch without creating pinched boundaries.
     * @param edge Edge to process.
     * @return False for stale handles or invalid results, leaving the mesh unchanged.
     */
    bool Delete(const Edge edge);

    /**
     * @brief Removes the selected patch without creating pinched boundaries.
     * @param edges Edges participating in the operation.
     * @param count Number of entries to process.
     * @return False for stale handles or invalid results, leaving the mesh unchanged.
     */
    bool Delete(const Edge* edges, size_t count);

    /**
     * @brief Applies the dissolve operation to the current selection.
     * @param h Halfedge handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool Dissolve(Halfedge h);

    /**
     * @brief Applies the dissolve operation to the current selection.
     * @param e Edge handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool Dissolve(Edge e);

    /**
     * @brief Retrieves the dissolve all not border of the edge editing operation.
     * @return True if the requested operation succeeds.
     */
    bool DissolveAllNotBorder();

    /**
     * @brief Retrieves the dissolve coplanar of the edge editing operation.
     * @return True if the requested operation succeeds.
     */
    bool DissolveCoplanar();

    /**
     * @brief Calculates the ring cut line segment sequence.
     * @param h Halfedge handle in the active mesh.
     * @param path Input or output path.
     * @param closed Flag controlling closed.
     * @return True if the requested operation succeeds.
     */
    bool CalcRingCutLineSegmentSequence(
        const Halfedge                    h,
        XOS::TS::Math3D::LineSegmentPath* path,
        bool*                             closed = nullptr) const;

    /**
     * @brief Calculates the ring cut line segment sequence.
     * @param edge Edge to process.
     * @param path Input or output path.
     * @param closed Flag controlling closed.
     * @return True if the requested operation succeeds.
     */
    bool CalcRingCutLineSegmentSequence(
        const Edge                        edge,
        XOS::TS::Math3D::LineSegmentPath* path,
        bool*                             closed = nullptr) const;

    /**
     * @brief Applies the ring cut operation to the current selection.
     * @param edge Edge to process.
     * @param context Shared operation ringcut context handle.
     * @return Ring cut.
     */
    Halfedge RingCut(const Edge edge, std::shared_ptr<OPRingcutContext> context);

    /**
     * @brief Splits the selection through its center.
     * @return True if the requested operation succeeds.
     */
    bool CenterSplit();

    /**
     * @brief Splits the selection through its center.
     * @param h Halfedge handle in the active mesh.
     * @return Center split.
     */
    Halfedge CenterSplit(const Halfedge h);

    /**
     * @brief Applies the center split slant operation to the current selection.
     * @param h Halfedge handle in the active mesh.
     * @return Center split slant.
     */
    Halfedge CenterSplitSlant(const Halfedge h);

    /**
     * @brief Splits the selection through its center.
     * @param e Edge handle in the active mesh.
     * @return Center split.
     */
    Vertex CenterSplit(const Edge e);

    /**
     * @brief Duplicates a side across its two adjacent midpoints with a finite quad strip.
     * @param h Halfedge handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool Duplicate(const Halfedge h);

    /**
     * @brief Splits a nonadjacent fan sector with a finite edge toward its neighbor centroid.
     * @param h0 First directed halfedge.
     * @param h1 Second directed halfedge.
     * @return True if the requested operation succeeds.
     */
    bool Exhaustion(const Halfedge h0, const Halfedge h1);

    /**
     * @brief Applies the extrusion operation to the current selection.
     * @param edge Selected boundary edge.
     * @param context Shared operation extrusion context handle.
     * @param offset Displacement or starting offset.
     * @return True if the requested operation succeeds.
     */
    bool Extrusion(const Edge edge, std::shared_ptr<OPExtrusionContext> context, float offset);

    /**
     * @brief Applies the extrusion operation to the current selection.
     * @param edges Selected boundary edges.
     * @param count Number of entries to process.
     * @param context Shared operation extrusion context handle.
     * @param offset Displacement or starting offset.
     * @return True if the requested operation succeeds.
     */
    bool Extrusion(
        const Edge*                         edges,
        size_t                              count,
        std::shared_ptr<OPExtrusionContext> context,
        float                               offset);

    /**
     * @brief Stages the selected rim until its context receives a valid displacement.
     * @param edges Edges participating in the operation.
     * @param count Number of entries to process.
     * @param context Shared operation pullout context handle.
     * @return True if the requested operation succeeds.
     */
    bool PullOut(const Edge* edges, size_t count, std::shared_ptr<OPPulloutContext> context);

    /**
     * @brief Splits intersected polygon faces and retains both sides of the plane.
     * @param plane Reference plane.
     * @return True if the requested operation succeeds.
     */
    bool Cut(const XOS::TS::Math3D::Plane& plane);

    /**
     * @brief Collapses a directed edge into its target vertex.
     * @param h Halfedge handle in the active mesh.
     * @param result Destination for the result.
     * @return True if the requested operation succeeds.
     */
    bool Collapse(const Halfedge h, Vertex* result);

    /**
     * @brief Applies the drift operation to the current selection.
     * @param h Halfedge handle in the active mesh.
     * @param context Shared operation drift context handle.
     * @param offset Displacement or starting offset.
     * @return True if the requested operation succeeds.
     */
    bool Drift(const Halfedge h, std::shared_ptr<OPDriftContext> context, float offset);

    /**
     * @brief Applies the drift operation to the current selection.
     * @param h Halfedge handle in the active mesh.
     * @param count Number of entries to process.
     * @param context Shared operation drift context handle.
     * @param offset Displacement or starting offset.
     * @return True if the requested operation succeeds.
     */
    bool
    Drift(const Halfedge* h, size_t count, std::shared_ptr<OPDriftContext> context, float offset);

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param edges Edges participating in the operation.
     * @param count Number of entries to process.
     * @param matrix Transformation matrix.
     * @return True if the requested operation succeeds.
     */
    bool Transform(const Edge* edges, size_t count, const glm::mat4& matrix);

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Mesh>& mesh_;
};

}

#endif
