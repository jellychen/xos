/**
 * @file mesh-normal.cc
 * @brief Mesh normal for halfedge mesh.
 */

#include "mesh.h"

#include "algorithms/normals.h"

namespace XOS::TS::Surface {

/**
 * @brief Creates the effective faces normal.
 */
void Mesh::MakeEffectiveFacesNormal() {
    FaceNormals(*this);
}

/**
 * @brief Creates the effective faces vertices normal.
 * @return True if the requested operation succeeds.
 */
bool Mesh::MakeEffectiveFacesVerticesNormal() {
    MakeEffectiveFacesNormal();
    VertexNormalsIfFaceNormalsValid(*this);
    return true;
}

}
