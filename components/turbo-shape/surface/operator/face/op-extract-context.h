/**
 * @file op-extract-context.h
 * @brief Op extract context for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_OP_EXTRACT_CONTEXT_H
#define TS_SURFACE_OPERATOR_FACE_OP_EXTRACT_CONTEXT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Translates the extracted vertices from their original positions.
 */
class OPExtractContext final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation extract
     * context.
     * @param mesh Shared mesh handle.
     */
    OPExtractContext(std::shared_ptr<Mesh> mesh);

    /**
     * @brief Provides the new face handles in selection order.
     * @return Borrowed handles on the mesh after extraction.
     */
    const std::vector<Face>& Faces() const;

    /**
     * @brief Moves the extracted faces from their original positions without cumulative drift.
     * @param offset Absolute translation in model units.
     * @return False for a stale range, zero displacement or nonfinite input.
     */
    [[nodiscard]] bool SetOffset(const Point& offset);

private:

    /**
     * @brief Polygon data in face order.
     */
    std::vector<Face> faces_;

    /**
     * @brief Positions of the consecutive new vertex slots, independent of subsequent frames.
     */
    std::vector<Point> starts_;
    size_t             first_vertex_ = 0;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;
};

}

#endif
