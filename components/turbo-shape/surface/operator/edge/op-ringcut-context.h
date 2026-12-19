/**
 * @file op-ringcut-context.h
 * @brief Op ringcut context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_OP_RINGCUT_CONTEXT_H
#define TS_SURFACE_OPERATOR_EDGE_OP_RINGCUT_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "surface/operator/drag-normals.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Moves the vertices of one connected ring on their original edge rails.
 */
class OPRingcutContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation ringcut
     * context.
     * @param mesh Shared mesh handle.
     */
    OPRingcutContext(std::shared_ptr<Mesh> mesh);

    /**
     * @brief Records the source and target position of one vertex for an interactive edit.
     */
    struct V {
        /**
         * @brief Vertex associated with this record.
         */
        Vertex vertex_;

        /**
         * @brief Initial position or range boundary.
         */
        glm::vec3 start_ = {0, 0, 0};

        /**
         * @brief Past-the-end position.
         */
        glm::vec3 end_ = {0, 0, 0};
    };

    /**
     * @brief Reports the current relative displacement.
     * @return Percent offset.
     */
    float PercentOffset() const;

    /**
     * @brief Updates the displacement relative to the reference length.
     * @param percentOffset Relative offset as a fraction of the reference length.
     */
    void SetPercentOffset(float percentOffset);

private:

    /**
     * @brief Offset of the percent.
     */
    float percent_offset_ = 0;

    /**
     * @brief Corner handles on either side of a rail. Each new chord has its own UV corner.
     */
    struct Side {
        /**
         * @brief Source corners in rail order, inserted corner, and its optional copy on a chord.
         */
        Halfedge from_, to_, middle_, copy_;
    };

    /**
     * @brief Interpolation sources for one edge on a mesh with custom attributes.
     */
    struct Attributes {
        /**
         * @brief Original endpoint vertices.
         */
        Vertex from_, to_;

        /**
         * @brief Independent forward and reverse face corners, including UV seams.
         */
        Side left_, right_;

        /**
         * @brief Endpoint that supplied the last discrete attribute values.
         */
        bool far_ = false;
    };

    /**
     * @brief Starting coordinates of each inserted vertex, in split order.
     */
    std::vector<V> vs_;

    /**
     * @brief Optional per-rail properties, absent for geometry-only edits.
     */
    std::vector<Attributes> attributes_;

    /**
     * @brief Rails following the first one up to this end index run in the opposite direction.
     */
    size_t reverse_end_ = 1;

    /**
     * @brief Vertex slots after the initial cut, used to discard retired handles.
     */
    size_t vertex_slots_ = 0;

    /**
     * @brief Dependencies of existing normal caches.
     */
    Surface::Detail::DragNormals normals_;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;
};

}

#endif
