/**
 * @file mesh-dump.cc
 * @brief Mesh dump for halfedge mesh.
 */

#include "mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Writes diagnostic data for the current geometry.
 * @param v Vertex handle in the active mesh.
 */
void Mesh::Dump(const Vertex& v) const {
    if (!Available(v)) {
        printf("dump-vertex: not available\n");
    } else {
        auto p = ToGLM(GetPosition(v));
        printf("dump-vertex: id: %d position: %f %f %f\n", v.Index(), p.x, p.y, p.z);
    }
}

/**
 * @brief Dumps the all vertices.
 */
void Mesh::DumpAllVertices() const {
    for (const auto& v : Vertices()) {
        Dump(v);
    }
}

/**
 * @brief Dumps the face vertices.
 * @param face Face to process.
 */
void Mesh::DumpFaceVertices(const Face& face) const {
    if (!Available(face)) {
        printf("dump-face-v: not available\n");
    } else {
        printf("dump-face-v: id: %d vertices:", face.Index());
        for (const auto& v : Vertices(face)) {
            printf(" %d", v.Index());
        }
        printf("\n");
    }
}

/**
 * @brief Dumps the all faces vertices.
 */
void Mesh::DumpAllFacesVertices() const {
    for (const auto& f : Faces()) {
        DumpFaceVertices(f);
    }
}

/**
 * @brief Dumps the face edges.
 * @param face Face to process.
 */
void Mesh::DumpFaceEdges(const Face& face) const {
    if (!Available(face)) {
        printf("dump-face-e: not available\n");
    } else {
        printf("dump-face-e: id: %d edges:", face.Index());
        for (const auto& h : Halfedges(face)) {
            printf(" %d", GetEdge(h).Index());
        }
        printf("\n");
    }
}

/**
 * @brief Dumps the all faces edges.
 */
void Mesh::DumpAllFacesEdges() const {
    for (const auto& f : Faces()) {
        DumpFaceEdges(f);
    }
}

}
