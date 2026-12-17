/**
 * @file voxels-to-convex.cc
 * @brief Voxels to convex for model conversion.
 */

#include "voxels.h"

#include "voxels/build-mesh.h"
#include "voxels/build-mesh-adapter.h"
#include "bvh/convex-hull.h"
#include "voxels/voxels.h"

namespace XOS::TS::Convert {

namespace {

/**
 * @brief Adapter for representation conversion.
 */
class Adapter : public VoxelsMeshAdapter {
public:

    /**
     * @brief Initializes the adapter with its default state.
     */
    Adapter() = default;

    /**
     * @brief Receives a generated vertex in model coordinates.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    virtual void NewVertex(float x, float y, float z) override {
        if (!hull_) {
            hull_ = std::make_shared<ConvexHull>();
        }
        hull_->AddPoint(x, y, z);
    }

    /**
     * @brief Shared ownership of the hull.
     */
    std::shared_ptr<ConvexHull> hull_;
};

}

/**
 * @brief Constructs the convex hull of the input positions.
 * @param voxels Sparse voxel grid.
 * @param isovalue Scalar level of the extracted surface.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<ConvexHull> VoxelConversion::ToConvex(const Voxels* voxels, double isovalue) {
    if (!voxels || voxels->Empty()) {
        return {};
    }

    Adapter adapter;
    if (VoxelsBuildMesh::Build(const_cast<Voxels*>(voxels), &adapter, isovalue)) {
        if (adapter.hull_) {
            adapter.hull_->Calc();
            return adapter.hull_;
        }
    }

    return {};
}

}
