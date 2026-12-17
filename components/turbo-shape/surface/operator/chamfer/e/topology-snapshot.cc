/**
 * @file topology-snapshot.cc
 * @brief Topology snapshot for halfedge mesh.
 */

#include "topology-snapshot.h"

#include <cstdint>

namespace XOS::TS::Surface::Chamfer::E {

/**
 * @brief Applies the capture face loop operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @return Capture face loop.
 */
FaceLoop CaptureFaceLoop(const Mesh* mesh, const Face* face) {
    FaceLoop loop;
    if (nullptr == mesh || nullptr == face || !mesh->Available(*face)) {
        return loop;
    }

    loop.face_ = *face;
    loop.vertices_.reserve(mesh->Valence(*face));
    for (const auto vertex : mesh->Vertices(*face)) {
        loop.vertices_.emplace_back(vertex);
    }

    return loop;
}

/**
 * @brief Applies the capture affected face loops operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selectedEdges Edges selected for the edit.
 * @return Capture affected face loops.
 */
std::vector<FaceLoop> CaptureAffectedFaceLoops(
    const Mesh*           mesh,
    std::span<const Edge> selectedEdges) {
    std::vector<FaceLoop> loops;
    if (nullptr == mesh || selectedEdges.empty()) {
        return loops;
    }

    std::vector<std::uint8_t> faceMask(mesh->FacesSize(), 0);
    for (const auto edge : selectedEdges) {
        if (!IsValidBevelEdge(mesh, &edge)) {
            continue;
        }

        for (size_t side = 0; side < 2; ++side) {
            const auto halfedge  = mesh->GetHalfedge(edge, side);
            const auto face      = mesh->GetFace(halfedge);
            const auto faceIndex = static_cast<size_t>(face.Index());
            if (mesh->Available(face) && faceIndex < faceMask.size() && faceMask[faceIndex] == 0) {
                faceMask[faceIndex] = 1;
                loops.emplace_back(CaptureFaceLoop(mesh, &face));
            }
        }
    }

    return loops;
}

/**
 * @brief Tests whether the chamfer editing is valid bevel edge.
 * @param mesh Surface mesh borrowed for the operation.
 * @param edge Edge to process.
 * @return True when the input is valid bevel edge.
 */
bool IsValidBevelEdge(const Mesh* mesh, const Edge* edge) {
    if (nullptr == mesh || nullptr == edge || !mesh->Available(*edge)) {
        return false;
    }
    if (mesh->IsBoundary(*edge)) {
        return false;
    }
    const auto h0 = mesh->GetHalfedge(*edge, 0);
    const auto h1 = mesh->GetHalfedge(*edge, 1);
    return mesh->Available(mesh->GetFace(h0)) && mesh->Available(mesh->GetFace(h1));
}

}
