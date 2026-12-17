/**
 * @file op.h
 * @brief Op for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_OP_H
#define TS_SURFACE_OPERATOR_FACE_OP_H

#include "base/require.h"
#include "base/containers/nonheap.h"
#include "base/math/matrix.h"
#include "base/math/vector.h"
#include "surface/mesh.h"
#include "surface/mesh-connected-faces-cluster.h"

namespace XOS::TS::Surface::FaceOps {

class OPMergeContext;
class OPExtractContext;
class OPHauloutContext;
class OPExtrudeContext;
class OPCenterSplitContext;

/**
 * @brief Applies face editing operations to the active mesh.
 */
class OP final : public XOS::TS::Base::Nonheap {
public:

    /**
     * @brief Initializes the face editing operation from the supplied parameters.
     * @param mesh Shared mesh handle passed by reference.
     * @param matrix Transformation matrix.
     */
    OP(std::shared_ptr<Mesh>& mesh, const glm::mat4& matrix = glm::identity<glm::mat4>());

    /**
     * @brief Applies the correct normal operation to the current selection.
     * @param normal Normal direction in model space.
     * @return Correct normal.
     */
    glm::vec3 CorrectNormal(const glm::vec3& normal);

    /**
     * @brief Removes the selected patch without creating pinched boundaries.
     * @param face Face to process.
     * @return False for stale handles or invalid results, leaving the mesh unchanged.
     */
    bool Delete(const Face face);

    /**
     * @brief Removes the selected patch without creating pinched boundaries.
     * @param faces Faces participating in the operation.
     * @param count Number of entries to process.
     * @return False for stale handles or invalid results, leaving the mesh unchanged.
     */
    bool Delete(const Face* faces, size_t count);

    /**
     * @brief Computes the geometric center in model coordinates.
     * @param face Face to process.
     * @return Position in model coordinates.
     */
    glm::vec3 CalcCenter(const Face face) const;

    /**
     * @brief Computes the geometric center in model coordinates.
     * @param faces Faces participating in the operation.
     * @param count Number of entries to process.
     * @return Position in model coordinates.
     */
    glm::vec3 CalcCenter(const Face* faces, size_t count) const;

    /**
     * @brief Computes normals from the incident geometry.
     * @return True if the requested operation succeeds.
     */
    bool CalcNormal();

    /**
     * @brief Computes normals from the incident geometry.
     * @param face Face to process.
     * @return Normal.
     */
    glm::vec3 CalcNormal(const Face face);

    /**
     * @brief Computes normals from the incident geometry.
     * @param faces Faces participating in the operation.
     * @param count Number of entries to process.
     * @return Normal.
     */
    glm::vec3 CalcNormal(const Face* faces, size_t count);

    /**
     * @brief Applies the statistics all vertices operation to the current selection.
     * @param faces Faces participating in the operation.
     * @param count Number of entries to process.
     * @param vertices Vertex data in traversal order.
     * @return True if the requested operation succeeds.
     */
    bool StatisticsAllVertices(const Face* faces, size_t count, std::vector<Vertex>& vertices)
        const;

    /**
     * @brief Applies the statistics all edges operation to the current selection.
     * @param faces Faces participating in the operation.
     * @param count Number of entries to process.
     * @param edges Edges participating in the operation.
     * @return True if the requested operation succeeds.
     */
    bool StatisticsAllEdges(const Face* faces, size_t count, std::vector<Edge>& edges) const;

    /**
     * @brief Applies the catmull clark operation to the current selection.
     * @param level Refinement or hierarchy level.
     * @return True if the requested operation succeeds.
     */
    bool CatmullClark(int level = 1);

    /**
     * @brief Retrieves the coplanar subdivision of the face editing operation.
     * @return True if the requested operation succeeds.
     */
    bool CoplanarSubdivision();

    /**
     * @brief Applies the coplanar subdivision operation to the current selection.
     * @param level Refinement or hierarchy level.
     * @return True if the requested operation succeeds.
     */
    bool CoplanarSubdivision(int level);

    /**
     * @brief Splits the selection through its center.
     * @param context Shared operation center split context handle.
     * @return True if the requested operation succeeds.
     */
    bool CenterSplit(std::shared_ptr<OPCenterSplitContext> context);

    /**
     * @brief Splits the selection through its center.
     * @param face Face to process.
     * @param context Shared operation center split context handle passed by reference.
     * @return True if the requested operation succeeds.
     */
    bool CenterSplit(const Face face, std::shared_ptr<OPCenterSplitContext>& context);

    /**
     * @brief Decomposes the supplied polygons into triangles.
     * @return True if the requested operation succeeds.
     */
    bool Triangulate();

    /**
     * @brief Applies the planarization operation to the current selection.
     * @param face Face to process.
     * @return True if the requested operation succeeds.
     */
    bool Planarization(const Face face);

    /**
     * @brief Applies the planarization operation to the current selection.
     * @param face Face to process.
     * @param count Number of entries to process.
     * @return True if the requested operation succeeds.
     */
    bool Planarization(const Face* face, size_t count);

    /**
     * @brief Applies the planarization circular operation to the current selection.
     * @param face Face to process.
     * @return True if the requested operation succeeds.
     */
    bool PlanarizationCircular(const Face face);

    /**
     * @brief Collapses a directed edge into its target vertex.
     * @param face Face to process.
     * @param result Destination for the result.
     * @return True if the requested operation succeeds.
     */
    bool Collapse(const Face face, Vertex* result);

    /**
     * @brief Collects the geometry selected by the provided indices.
     * @param faces Faces participating in the operation.
     * @param count Number of entries to process.
     * @param context Shared operation extract context handle.
     * @return True if the requested operation succeeds.
     */
    bool Extract(const Face* faces, size_t count, std::shared_ptr<OPExtractContext> context);

    /**
     * @brief Combines the selected elements into one result.
     * @param faces Faces participating in the operation.
     * @param count Number of entries to process.
     * @param context Shared operation merge context handle.
     * @return True if the requested operation succeeds.
     */
    bool Merge(const Face* faces, size_t count, std::shared_ptr<OPMergeContext> context);

    /**
     * @brief Stages a haulout. SetOffset publishes the first valid result.
     * @param faces Faces participating in the operation.
     * @param count Number of entries to process.
     * @param separately Flag controlling separately.
     * @param context Shared operation haulout context handle.
     * @return True if the requested operation succeeds.
     */
    bool Haulout(
        const Face*                       faces,
        size_t                            count,
        bool                              separately,
        std::shared_ptr<OPHauloutContext> context);

    /**
     * @brief Stages a haulout. SetOffset publishes the first valid result.
     * @param cluster Cluster.
     * @param context Shared operation haulout context handle.
     * @return True if the requested operation succeeds.
     */
    bool Haulout(
        const MeshConnectedFacesCluster&  cluster,
        std::shared_ptr<OPHauloutContext> context);

    /**
     * @brief Stages an inset. SetOffset publishes the first valid result.
     * @param faces Faces participating in the operation.
     * @param count Number of entries to process.
     * @param separately Flag controlling separately.
     * @param context Shared operation haulout context handle.
     * @return True if the requested operation succeeds.
     */
    bool Inset(
        const Face*                       faces,
        size_t                            count,
        bool                              separately,
        std::shared_ptr<OPHauloutContext> context);

    /**
     * @brief Stages independent face extrusions. SetOffset publishes the first valid result.
     * @param faces Faces participating in the operation.
     * @param count Number of entries to process.
     * @param context Shared operation extrude context handle.
     * @return True if the requested operation succeeds.
     */
    bool
    ExtrudeSeparately(const Face* faces, size_t count, std::shared_ptr<OPExtrudeContext> context);

    /**
     * @brief Stages an extrusion. SetOffset publishes the first valid result.
     * @param faces Faces participating in the operation.
     * @param count Number of entries to process.
     * @param context Shared operation extrude context handle.
     * @return True if the requested operation succeeds.
     */
    bool Extrude(const Face* faces, size_t count, std::shared_ptr<OPExtrudeContext> context);

    /**
     * @brief Stages an extrusion. SetOffset publishes the first valid result.
     * @param cluster Cluster.
     * @param context Shared operation extrude context handle.
     * @return True if the requested operation succeeds.
     */
    bool Extrude(
        const MeshConnectedFacesCluster&  cluster,
        std::shared_ptr<OPExtrudeContext> context);

private:

    /**
     * @brief Prepares all selected face regions on one private mesh version.
     * @param faces Face handles in the active mesh.
     * @param count Number of input handles.
     * @param separately Treat adjacent selected faces as independent regions.
     * @param context Session bound to the active mesh.
     * @param region Optional precomputed cluster with selected oriented border edges.
     * @return True if every region was staged without modifying the active mesh.
     */
    template <class Context>
    bool StageOffset(
        const Face*                      faces,
        size_t                           count,
        bool                             separately,
        const std::shared_ptr<Context>&  context,
        const MeshConnectedFacesCluster* region = nullptr);

    /**
     * @brief Builds extrusion side walls on a private version at zero displacement.
     * @param cluster Validated selected region.
     * @param context Destination for absolute displacement records.
     * @return False for a region without a usable rim.
     */
    bool BuildOffset(const MeshConnectedFacesCluster& cluster, OPExtrudeContext& context);

    /**
     * @brief Builds inset side walls on a private version at zero displacement.
     * @param cluster Validated selected region.
     * @param context Destination for absolute displacement records.
     * @return False for a region without a usable rim.
     */
    bool BuildOffset(const MeshConnectedFacesCluster& cluster, OPHauloutContext& context);

    /**
     * @brief Transform in the current coordinate frame.
     */
    glm::mat4 matrix_ = glm::identity<glm::mat4>();

    /**
     * @brief Matrix inverse.
     */
    glm::mat4 matrix_inverse_ = glm::identity<glm::mat4>();

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Mesh>& mesh_;
};

}

#endif
