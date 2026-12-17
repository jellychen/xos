/**
 * @file voxels-to-csg-polygon.cc
 * @brief Voxels to csg polygon for model conversion.
 */

#include "voxels.h"

#include "voxels/build-mesh.h"
#include "voxels/build-mesh-adapter.h"
#include "boolean/csg-polygon-builder.h"
#include "boolean/csg-polygon.h"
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
    Adapter() {
    }

    /**
     * @brief Receives a generated vertex in model coordinates.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    virtual void NewVertex(float x, float y, float z) override {
        builder_.AddVertex(x, y, z);
    }

    /**
     * @brief Receives a generated polygon in boundary order.
     * @param a First corner in boundary order.
     * @param b Second corner in boundary order.
     * @param c Third corner in boundary order.
     */
    virtual void NewFace(int a, int b, int c) override {
        builder_.AddFace(a, b, c);
        has_content_ = true;
    }

    /**
     * @brief Receives a generated polygon in boundary order.
     * @param a First corner in boundary order.
     * @param b Second corner in boundary order.
     * @param c Third corner in boundary order.
     * @param d Fourth corner in boundary order.
     */
    virtual void NewFace(int a, int b, int c, int d) override {
        builder_.AddFace(a, b, c, d);
        has_content_ = true;
    }

    /**
     * @brief Whether the current instance has content.
     */
    bool has_content_ = false;

    /**
     * @brief Builder.
     */
    CsgPolygonBuilder builder_;
};

}

/**
 * @brief Builds the polygon representation used by the boolean evaluator.
 * @param voxels Sparse voxel grid.
 * @param isovalue Scalar level of the extracted surface.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<CsgPolygon> VoxelConversion::ToCsgPolygon(const Voxels* voxels, double isovalue) {
    if (!voxels || voxels->Empty()) {
        return {};
    }

    Adapter adapter;
    if (VoxelsBuildMesh::Build(const_cast<Voxels*>(voxels), &adapter, isovalue)) {
        if (adapter.has_content_) {
            return adapter.builder_.Build();
        }
    }

    return {};
}

}
