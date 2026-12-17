/**
 * @file shape.h
 * @brief Shape for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_ROUND_SHAPES_SHAPE_H
#define TS_SURFACE_OPERATOR_CHAMFER_ROUND_SHAPES_SHAPE_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "surface/mesh.h"
#include "surface/embedded/shapes.h"
#include "surface/operator/chamfer/e/isolate.h"
#include "surface/operator/chamfer/e/op.h"
#include "surface/operator/chamfer/v/op.h"

namespace XOS::TS::Surface::Chamfer::RoundShapes {

/**
 * @brief Shape for chamfer editing.
 */
class Shape : public std::enable_shared_from_this<Shape> {
public:

    /**
     * @brief Releases the resources held by this shape.
     */
    virtual ~Shape() = default;

    /**
     * @brief Retrieves the tag.
     * @return Borrowed pointer to the tag, valid while its owner retains the storage.
     * @throws std::runtime_error Not implement.
     */
    virtual const char* GetTag() const {
        throw std::runtime_error("not implement");
    }

    /**
     * @brief Creates a bevel along the selected geometry.
     * @param offset Displacement or starting offset.
     * @return True if the requested operation succeeds.
     */
    virtual bool Bevel(float offset) = 0;

    /**
     * @brief Rounds the junction of consecutive segments with a fillet.
     * @param segmentsCount Number of segments along the generated profile.
     * @return True if the requested operation succeeds.
     */
    virtual bool FilletRoundCorner(size_t segmentsCount) = 0;

    /**
     * @brief Returns the mesh associated with this operation.
     * @return Shared ownership of the resulting mesh.
     */
    virtual std::shared_ptr<Mesh> GetMesh() const = 0;
};

}

#endif
