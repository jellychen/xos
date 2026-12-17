/**
 * @file sparse-voxels.cc
 * @brief Sparse voxels for polygon soup.
 */

#include "sparse-voxels.h"

#include "voxels/voxels-soup-builder.h"
#include "voxels/build-mesh-adapter.h"
#include "voxels/build-mesh.h"
#include "soup/soup-creator.h"

namespace XOS::TS::Remesher {

/**
 * @brief Reconstructs the surface at the requested resolution.
 * @param soup Polygon soup borrowed for the operation.
 * @param voxelSize World-space length of one voxel edge.
 * @param band Half-width of the narrow band in voxels.
 * @param isovalue Scalar level of the extracted surface.
 * @return Shared ownership of the resulting soup.
 */
std::shared_ptr<Soup>
SparseVoxels::Remesh(const Soup* soup, float voxelSize, float band, double isovalue) {
    if (!soup || soup->Empty() || voxelSize < 0 || band < 0) {
        return {};
    }

    VoxelsSoupBuilder builder(const_cast<Soup*>(soup));
    auto              voxels = builder.Build(voxelSize, band);
    if (voxels.Empty()) {
        return {};
    }

    /**
     * @brief Adapter for polygon soup.
     */
    class Adapter : public VoxelsMeshAdapter {
    public:

        virtual void ReserveVertices(size_t count) override {
            creator_.ReserveVerticesCount(count);
        }

        virtual void ReserveFaces(size_t count) override {
            creator_.ReserveFacesCount(count);
        }

        virtual void NewVertex(float x, float y, float z) override {
            creator_.AddVertex(x, y, z);
        }

        virtual void NewFace(int a, int b, int c) override {
            creator_.AddTriangle(a, b, c);
        }

        virtual void NewFace(int a, int b, int c, int d) override {
            creator_.AddQuad(a, b, c, d);
        }

        /**
         * @brief Creator.
         */
        SoupCreator creator_;
    };

    Adapter adapter;
    if (!VoxelsBuildMesh::Build(&voxels, &adapter, isovalue)) {
        return {};
    }

    return adapter.creator_.Build();
}

}
