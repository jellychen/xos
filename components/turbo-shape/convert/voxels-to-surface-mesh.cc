/**
 * @file voxels-to-surface-mesh.cc
 * @brief Voxels to surface mesh for model conversion.
 */

#include "voxels.h"

#include "voxels/build-mesh.h"
#include "voxels/build-mesh-adapter.h"
#include "surface/mesh.h"
#include "voxels/voxels.h"

namespace XOS::TS::Convert {

inline namespace {
/**
 * @brief Adapter for representation conversion.
 */
class Adapter : public VoxelsMeshAdapter {
public:

    /**
     * @brief Initializes the adapter with its default state.
     */
    Adapter() {
        mesh_ = std::make_shared<Surface::Mesh>();
    }

    /**
     * @brief Preallocates the welded vertices and two edges per surface-net quad.
     * @param count Exact number of generated vertices.
     */
    void ReserveVertices(size_t count) override {
        mesh_->reserve(count, 2 * count, count);
    }

    /**
     * @brief Receives a generated vertex in model coordinates.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    virtual void NewVertex(float x, float y, float z) override {
        mesh_->AddVertex(x, y, z);
    }

    /**
     * @brief Receives a generated polygon in boundary order.
     * @param a First corner in boundary order.
     * @param b Second corner in boundary order.
     * @param c Third corner in boundary order.
     */
    virtual void NewFace(int a, int b, int c) override {
        mesh_->AddTriangle(Surface::Vertex(a), Surface::Vertex(b), Surface::Vertex(c));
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
        mesh_->AddQuad(
            Surface::Vertex(a), Surface::Vertex(b), Surface::Vertex(c), Surface::Vertex(d));
        has_content_ = true;
    }

    /**
     * @brief Whether the current instance has content.
     */
    bool has_content_ = false;

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Surface::Mesh> mesh_;
};

}

/**
 * @brief Builds an editable halfedge mesh from the input geometry.
 * @param voxels Sparse voxel grid.
 * @param isovalue Scalar level of the extracted surface.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Surface::Mesh> VoxelConversion::ToMesh(const Voxels* voxels, double isovalue) {
    if (!voxels || voxels->Empty()) {
        return {};
    }

    Adapter adapter;
    if (VoxelsBuildMesh::Build(const_cast<Voxels*>(voxels), &adapter, isovalue)) {
        if (adapter.mesh_ && adapter.has_content_) {
            return adapter.mesh_;
        }
    }

    return {};
}

std::shared_ptr<Surface::Mesh> VoxelConversion::ToTriangles(const Voxels* voxels) {
    Adapter adapter;
    if (VoxelsBuildMesh::BuildTriangles(voxels, &adapter) && adapter.has_content_) {
        return adapter.mesh_;
    }
    return {};
}

}
