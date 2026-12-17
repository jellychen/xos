/**
 * @file csg-polygon-to-voxel.cc
 * @brief Csg polygon to voxel for model conversion.
 */

#include "csg-polygon.h"

#include "voxels/voxels-builder.h"
#include "boolean/csg-polygon-mesh-adapter.h"
#include "boolean/csg-polygon.h"
#include "voxels/voxels.h"

namespace XOS::TS::Convert {

inline namespace {
/**
 * @brief Adapter for representation conversion.
 */
class Adapter : public CsgPolygonMeshAdapter {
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
     * @param indices Ordered index buffer.
     * @param count Number of entries to process.
     */
    virtual void NewFace(const int* indices, unsigned int count) override {
        if (count < 3) {
            return;
        }
        has_content_ = true;
        builder_.AddFace(indices, count);
    }

    /**
     * @brief Builder.
     */
    VoxelsBuilder builder_;

    /**
     * @brief Whether the current instance has content.
     */
    bool has_content_ = false;
};

}

/**
 * @brief Samples a narrow-band signed distance field from the surface.
 * @param polygon Polygon boundary.
 * @param voxelSize World-space length of one voxel edge.
 * @param band Half-width of the narrow band in voxels.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Voxels>
PolygonConversion::ToVoxel(const CsgPolygon* polygon, float voxelSize, float band) {
    if (!polygon || 0 == polygon->VerticesCount() || band <= 0.0 || voxelSize <= 0) {
        return {};
    }

    Adapter adapter;
    const_cast<CsgPolygon*>(polygon)->LoopAsMeshSoup(&adapter);
    if (!adapter.has_content_) {
        return {};
    }

    /*
     * Build the voxels and return them.
     */
    return std::make_shared<Voxels>(adapter.builder_.Build(voxelSize, band));
}

}
