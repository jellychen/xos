/**
 * @file op-cut-performer.cc
 * @brief Op cut performer for halfedge mesh.
 */

#include "op-cut-performer.h"

#include "op-cut-context.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Initializes the operation cut performer from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 * @param plane Reference plane.
 * @throws std::invalid_argument Nullptr == mesh.
 */
OPCutPerformer::OPCutPerformer(Mesh* mesh, const XOS::TS::Math3D::Plane& plane) {
    if (nullptr == mesh) {
        throw std::invalid_argument("nullptr == mesh");
    }
    plane_ = plane;
    mesh_  = mesh;
}

/**
 * @brief Appends section segments without modifying the source face.
 * @param face Face to process.
 * @param segments Receives chords in intersection order.
 * @return True if the requested operation succeeds.
 */
bool OPCutPerformer::Calc(Face face, XOS::TS::Math3D::LineSegmentSequence& segments) const {
    std::vector<Detail::Section> sections;
    if (!Detail::SliceFace(*mesh_, face, plane_, sections)) {
        return false;
    }

    const auto start = segments.Count();
    for (const auto& section : sections) {
        segments.Append({glm::vec3(section[0].position_), glm::vec3(section[1].position_)});
    }
    return segments.Count() != start;
}

}
