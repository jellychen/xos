/**
 * @file icosahedron.h
 * @brief Icosahedron for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_ROUND_SHAPES_ICOSAHEDRON_H
#define TS_SURFACE_OPERATOR_CHAMFER_ROUND_SHAPES_ICOSAHEDRON_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "shape.h"

namespace XOS::TS::Surface::Chamfer::RoundShapes {

/**
 * @brief Icosahedron for chamfer editing.
 */
class Icosahedron final : public Shape {
public:

    /**
     * @brief Initializes the icosahedron with its default state.
     */
    Icosahedron();

    /**
     * @brief Retrieves the tag.
     * @return Borrowed pointer to the tag, valid while its owner retains the storage.
     */
    virtual const char* GetTag() const override {
        return "icosahedron";
    }

    /**
     * @brief Creates a bevel along the selected geometry.
     * @param offset Displacement or starting offset.
     * @return True if the requested operation succeeds.
     */
    virtual bool Bevel(float offset) override;

    /**
     * @brief Rounds the junction of consecutive segments with a fillet.
     * @param segmentsCount Number of segments along the generated profile.
     * @return True if the requested operation succeeds.
     */
    virtual bool FilletRoundCorner(size_t segmentsCount) override;

    /**
     * @brief Returns the mesh associated with this operation.
     * @return Shared ownership of the resulting mesh.
     */
    virtual std::shared_ptr<Mesh> GetMesh() const override;

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Mesh> mesh_;

    /**
     * @brief Owned chamfer e isolate storage.
     */
    std::unique_ptr<Chamfer::E::Isolate> chamfer_e_isolate_;
};

}

#endif
