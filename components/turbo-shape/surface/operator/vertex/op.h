/**
 * @file op.h
 * @brief Op for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_OP_H
#define TS_SURFACE_OPERATOR_VERTEX_OP_H

#include "base/require.h"
#include "base/containers/nonheap.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "surface/mesh.h"

#include <span>

namespace XOS::TS::Surface::VertexOps {

class OPChamferContext;
class OPExpandAndShrinkContext;
class OPExtrusionFaceContext;

/**
 * @brief Applies vertex editing operations to the active mesh.
 */
class OP final : public XOS::TS::Base::Nonheap {
public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this vertex editing
     * operation.
     * @param mesh Shared mesh handle passed by reference.
     */
    OP(std::shared_ptr<Mesh>& mesh);

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param matrix Transformation matrix.
     * @return True if the requested operation succeeds.
     */
    bool Transform(const glm::mat4& matrix);

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param vertices Vertex data in traversal order.
     * @param count Number of entries to process.
     * @param matrix Transformation matrix.
     * @return True if the requested operation succeeds.
     */
    bool Transform(const Vertex* vertices, size_t count, const glm::mat4& matrix);

    /**
     * @brief Removes the selected patch without creating pinched boundaries.
     * @param vertex Vertex handle in the active mesh.
     * @return False for stale handles or invalid results, leaving the mesh unchanged.
     */
    bool Delete(const Vertex vertex);

    /**
     * @brief Removes the selected patch without creating pinched boundaries.
     * @param vertices Vertex data in traversal order.
     * @param count Number of entries to process.
     * @return False for stale handles or invalid results, leaving the mesh unchanged.
     */
    bool Delete(const Vertex* vertices, size_t count);

    /**
     * @brief Computes the geometric center in model coordinates.
     * @param vertices Vertex data in traversal order.
     * @return Position in model coordinates.
     */
    glm::vec3 CalcCenter(std::span<const Vertex> vertices) const;

    /**
     * @brief Computes the geometric center in model coordinates.
     * @param vertices Vertex data in traversal order.
     * @param count Number of entries to process.
     * @return Position in model coordinates.
     */
    glm::vec3 CalcCenter(const Vertex* vertices, size_t count) const;

    /**
     * @brief Computes normals from the incident geometry.
     * @return True if the requested operation succeeds.
     */
    bool CalcNormal();

    /**
     * @brief Computes normals from the incident geometry.
     * @param vertex Vertex handle in the active mesh.
     * @return Normal.
     */
    glm::vec3 CalcNormal(const Vertex vertex);

    /**
     * @brief Computes normals from the incident geometry.
     * @param vertices Vertex data in traversal order.
     * @param count Number of entries to process.
     * @return Normal.
     */
    glm::vec3 CalcNormal(const Vertex* vertices, size_t count);

    /**
     * @brief Connects two distinct vertices belonging to a common polygon.
     * @param v0 First vertex.
     * @param v1 Second vertex.
     * @return Existing side, newly inserted chord or invalid handle for an invalid pair.
     */
    Halfedge Connect(const Vertex v0, const Vertex v1);

    /**
     * @brief Applies the extrusion face operation to the current selection.
     * @param context Shared operation extrusion face context handle.
     * @param percentOffset Relative offset as a fraction of the reference length.
     * @return True if the requested operation succeeds.
     */
    bool ExtrusionFace(std::shared_ptr<OPExtrusionFaceContext> context, float percentOffset = 0.2);

    /**
     * @brief Applies the extrusion face operation to the current selection.
     * @param vertex Vertex handle in the active mesh.
     * @param context Shared operation extrusion face context handle.
     * @param percentOffset Relative offset as a fraction of the reference length.
     * @return True if the requested operation succeeds.
     */
    bool ExtrusionFace(
        const Vertex                            vertex,
        std::shared_ptr<OPExtrusionFaceContext> context,
        float                                   percentOffset = 0.2);

    /**
     * @brief Builds a chamfer for the selection.
     * @param context Shared operation chamfer context handle.
     * @param percentOffset Relative offset as a fraction of the reference length.
     * @return True if the requested operation succeeds.
     */
    bool Chamfer(std::shared_ptr<OPChamferContext> context, float percentOffset = 0.1);

    /**
     * @brief Builds a chamfer for the selection.
     * @param vertex Vertex handle in the active mesh.
     * @param context Shared operation chamfer context handle.
     * @param percentOffset Relative offset as a fraction of the reference length.
     * @return True if the requested operation succeeds.
     */
    bool Chamfer(
        const Vertex                      vertex,
        std::shared_ptr<OPChamferContext> context,
        float                             percentOffset = 0.1);

    /**
     * @brief Applies the noise gaussian operation to the current selection.
     * @param sigma Standard deviation.
     * @param amplitude Noise amplitude.
     * @return True if the requested operation succeeds.
     */
    bool NoiseGaussian(float sigma, float amplitude);

    /**
     * @brief Applies the noise gaussian operation to the current selection.
     * @param vertices Vertex data in traversal order.
     * @param count Number of entries to process.
     * @param sigma Standard deviation.
     * @param amplitude Noise amplitude.
     * @return True if the requested operation succeeds.
     */
    bool NoiseGaussian(const Vertex* vertices, size_t count, float sigma, float amplitude);

    /**
     * @brief Retrieves the explode if non manifold of the vertex editing operation.
     * @return True if the requested operation succeeds.
     */
    bool ExplodeIfNonManifold();

    /**
     * @brief Applies the explode if non manifold operation to the current selection.
     * @param vertex Vertex handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool ExplodeIfNonManifold(const Vertex& vertex);

    /**
     * @brief Expands the and shrink.
     * @param pivot Pivot.
     * @param context Shared operation expand and shrink context handle.
     * @param uniform Flag controlling uniform.
     * @return True if the requested operation succeeds.
     */
    bool ExpandAndShrink(
        const glm::vec3&                          pivot,
        std::shared_ptr<OPExpandAndShrinkContext> context,
        bool                                      uniform = false);

    /**
     * @brief Expands the and shrink.
     * @param v Vertex handle in the active mesh.
     * @param pivot Pivot.
     * @param context Shared operation expand and shrink context handle.
     * @param uniform Flag controlling uniform.
     * @return True if the requested operation succeeds.
     */
    bool ExpandAndShrink(
        const Vertex                              v,
        const glm::vec3&                          pivot,
        std::shared_ptr<OPExpandAndShrinkContext> context,
        bool                                      uniform = false);

    /**
     * @brief Expands the and shrink.
     * @param vertices Vertex data in traversal order.
     * @param count Number of entries to process.
     * @param context Shared operation expand and shrink context handle.
     * @return True if the requested operation succeeds.
     */
    bool ExpandAndShrink(
        const Vertex*                             vertices,
        size_t                                    count,
        std::shared_ptr<OPExpandAndShrinkContext> context);

    /**
     * @brief Combines the selected elements into one result.
     * @param vertices Vertex data in traversal order.
     * @return Shared ownership of the resulting mesh.
     */
    std::shared_ptr<Mesh> Merge(const std::span<const Vertex> vertices);

    /**
     * @brief Applies the weld operation to the current selection.
     * @param targets Targets.
     * @param replacements Replacements.
     * @return Shared ownership of the resulting mesh.
     */
    std::shared_ptr<Mesh> Weld(std::span<const Vertex> targets, std::vector<Vertex>* replacements);

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Mesh>& mesh_;
};

}

#endif
