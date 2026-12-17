/**
 * @file op-merge-context.h
 * @brief Op merge context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_OP_MERGE_CONTEXT_H
#define TS_SURFACE_OPERATOR_FACE_OP_MERGE_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief operation merge context for face editing.
 */
class OPMergeContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation merge
     * context.
     * @param mesh Shared mesh handle.
     */
    OPMergeContext(std::shared_ptr<Mesh> mesh);

    /**
     * @brief Provides the faces in storage or incident order.
     * @return Range borrowing the stored faces.
     */
    const std::vector<Face>& Faces() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

private:

    /**
     * @brief Polygon data in face order.
     */
    std::vector<Face> faces_;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;
};

}

#endif
