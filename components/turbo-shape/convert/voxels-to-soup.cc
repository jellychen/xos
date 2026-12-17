/**
 * @file voxels-to-soup.cc
 * @brief Voxels to soup for model conversion.
 */

#include "voxels.h"

#include "voxels/build-mesh.h"
#include "voxels/build-mesh-adapter.h"
#include "soup/soup-creator.h"
#include "soup/soup.h"
#include "voxels/voxels.h"

namespace XOS::TS::Convert {

inline namespace {
/**
 * @brief Adapter for representation conversion.
 */
class Adapter : public VoxelsMeshAdapter {
public:

    /**
     * @brief Receives a generated vertex in model coordinates.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    virtual void NewVertex(float x, float y, float z) override {
        creator_.AddVertex(x, y, z);
    }

    /**
     * @brief Receives a generated polygon in boundary order.
     * @param a First corner in boundary order.
     * @param b Second corner in boundary order.
     * @param c Third corner in boundary order.
     */
    virtual void NewFace(int a, int b, int c) override {
        creator_.AddTriangle(a, b, c);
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
        creator_.AddQuad(a, b, c, d);
        has_content_ = true;
    }

    /**
     * @brief Whether the current instance has content.
     */
    bool has_content_ = false;

    /**
     * @brief Creator.
     */
    SoupCreator creator_;
};

}

/**
 * @brief Exports positions and indexed polygon loops into a soup.
 * @param voxels Sparse voxel grid.
 * @param isovalue Scalar level of the extracted surface.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Soup> VoxelConversion::ToSoup(const Voxels* voxels, double isovalue) {
    if (!voxels || voxels->Empty()) {
        return {};
    }

    Adapter adapter;
    if (VoxelsBuildMesh::Build(const_cast<Voxels*>(voxels), &adapter, isovalue)) {
        if (adapter.has_content_) {
            auto soup = std::make_shared<Soup>();
            adapter.creator_.Build(soup.get());
            return soup;
        }
    }

    return {};
}

}
