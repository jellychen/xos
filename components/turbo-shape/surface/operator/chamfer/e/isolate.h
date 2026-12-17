/**
 * @file isolate.h
 * @brief Isolate for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_ISOLATE_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_ISOLATE_H

#include "base/containers/noncopyable.h"
#include "surface/mesh.h"
#include "op.h"

namespace XOS::TS::Surface::Chamfer::E {

/**
 * @brief Isolate for chamfer editing.
 */
class Isolate final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this isolate.
     * @param mesh Shared mesh handle passed by reference.
     */
    explicit Isolate(std::shared_ptr<Mesh>& mesh);

    /**
     * @brief Checks for selected edges.
     * @return True if selected edges is available.
     */
    bool HasSelectedEdges() const;

    /**
     * @brief Adds the selected edge.
     * @param halfedge Directed halfedge in the active mesh.
     */
    void AddSelectedEdge(const Halfedge& halfedge);

    /**
     * @brief Adds the selected edge.
     * @param edge Edge to process.
     */
    void AddSelectedEdge(const Edge& edge);

    /**
     * @brief Creates a bevel along the selected geometry.
     * @param offset Displacement or starting offset.
     * @return True if the requested operation succeeds.
     */
    bool Bevel(float offset);

    /**
     * @brief Rounds the junction of consecutive segments with a fillet.
     * @param segmentsCount Number of segments along the generated profile.
     * @return True if the requested operation succeeds.
     */
    bool FilletRoundCorner(size_t segmentsCount);

    /**
     * @brief Restores the initial state.
     */
    void Reset();

    /**
     * @brief Retrieves the bevel.
     * @return Shared ownership of the resulting mesh.
     */
    std::shared_ptr<Mesh> GetBevel() const;

    /**
     * @brief Retrieves the bevel and fillet round corner.
     * @return Shared ownership of the resulting mesh.
     */
    std::shared_ptr<Mesh> GetBevelAndFilletRoundCorner() const;

    /**
     * @brief Returns the mesh associated with this operation.
     * @return Shared ownership of the resulting mesh.
     */
    std::shared_ptr<Mesh> GetMesh() const;

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Mesh> mesh_;

    /**
     * @brief Shared ownership of the mesh 0.
     */
    std::shared_ptr<Mesh> mesh_0_;

    /**
     * @brief Shared ownership of the mesh 1.
     */
    std::shared_ptr<Mesh> mesh_1_;

    /**
     * @brief Selected edges in storage order.
     */
    std::vector<Edge> selected_edges_;

    /**
     * @brief Offset from the reference position.
     */
    float offset_ = 0.0f;
};

}

#endif
