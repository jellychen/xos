/**
 * @file csg-polygon-to-surface-mesh.cc
 * @brief Csg polygon to surface mesh for model conversion.
 */

#include "csg-polygon.h"

#include "boolean/csg-polygon-mesh-adapter.h"
#include "boolean/csg-polygon.h"
#include "surface/mesh.h"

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
        mesh_ = std::make_shared<Surface::Mesh>();
    }

    /**
     * @brief Receives a generated vertex in model coordinates.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void NewVertex(float x, float y, float z) override {
        mesh_->AddVertex(x, y, z);
    }

    /**
     * @brief Receives a generated polygon in boundary order.
     * @param indices Ordered index buffer.
     * @param count Number of entries to process.
     */
    void NewFace(const int* indices, unsigned int count) override {
        if (count < 3) {
            return;
        }

        face_vertices_.clear();
        face_vertices_.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            face_vertices_.emplace_back(Surface::Vertex(indices[i]));
        }
        mesh_->AddFace(face_vertices_);
        has_content_ = true;
    }

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Surface::Mesh> mesh_;

    /**
     * @brief Whether the current instance has content.
     */
    bool has_content_ = false;

private:

    /**
     * @brief Face vertices in storage order.
     */
    std::vector<Surface::Vertex> face_vertices_;
};

}

/**
 * @brief Builds an editable halfedge mesh from the input geometry.
 * @param polygon Polygon boundary.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Surface::Mesh> PolygonConversion::ToMesh(const CsgPolygon* polygon) {
    if (!polygon || 0 == polygon->VerticesCount()) {
        return {};
    }

    /*
     * Convert the loop to a mesh soup.
     */
    Adapter adapter;
    polygon->LoopAsMeshSoup(&adapter);
    if (!adapter.has_content_ || !adapter.mesh_) {
        return {};
    }

    return adapter.mesh_;
}

}
