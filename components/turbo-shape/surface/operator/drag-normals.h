/**
 * @file drag-normals.h
 * @brief Records normal cache dependencies once for a fixed set of moving vertices.
 */

#ifndef TS_SURFACE_OPERATOR_DRAG_NORMALS_H
#define TS_SURFACE_OPERATOR_DRAG_NORMALS_H

#include "surface/algorithms/normals.h"

#include <algorithm>
#include <vector>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Updates only faces incident on moving vertices and the vertex normals using those faces.
 */
class DragNormals final {
public:

    /**
     * @brief Collects live handles without borrowing any writable property storage.
     * @param mesh The mesh after all edges and faces have been connected.
     * @param samples Moving vertices with their recorded starting coordinates.
     * @return False when a reserved normal name has the wrong property type.
     */
    bool Bind(const Mesh& mesh, const auto& samples) {
        faces_.clear();
        vertices_.clear();
        const bool face   = mesh.HasFaceProperty("f:normal");
        const bool vertex = mesh.HasVertexProperty("v:normal");
        if (!face && !vertex) {
            return true;
        }
        if ((face && !mesh.GetFaceProperty<Normal>("f:normal")) ||
            (vertex && !mesh.GetVertexProperty<Normal>("v:normal"))) {
            return false;
        }
        for (const auto& sample : samples) {
            for (auto f : mesh.Faces(sample.vertex_)) {
                faces_.push_back(f);
            }
        }
        const auto distinct = [](auto& list) {
            std::sort(list.begin(), list.end());
            list.erase(std::unique(list.begin(), list.end()), list.end());
        };
        distinct(faces_);
        if (vertex) {
            for (auto f : faces_) {
                for (auto v : mesh.Vertices(f)) {
                    vertices_.push_back(v);
                }
            }
            distinct(vertices_);
        }
        return true;
    }

    /**
     * @brief Refreshes existing cache entries after position writes using the precomputed ranges.
     * @param mesh Surface still using the captured topology.
     */
    void Refresh(Mesh& mesh) const {
        if (faces_.empty()) {
            return;
        }
        auto faces = mesh.GetFaceProperty<Normal>("f:normal");
        if (faces) {
            for (auto f : faces_) {
                faces.Set(f, LocalFaceNormal(mesh, f));
            }
        }
        auto vertices = mesh.GetVertexProperty<Normal>("v:normal");
        if (vertices) {
            for (auto v : vertices_) {
                vertices.Set(
                    v,
                    faces ? VertexNormalIfFaceNormalsValid(mesh, v, faces) : VertexNormal(mesh, v));
            }
        }
    }

private:

    /**
     * @brief Unique incident polygons and their corners, ordered by slot.
     */
    std::vector<Face>   faces_;
    std::vector<Vertex> vertices_;
};

}

#endif
