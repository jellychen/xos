/**
 * @file check-surface.h
 * @brief Independently verifies polygon output in the halfedge editing representation.
 */

#ifndef TS_TEST_CHECK_SURFACE_H
#define TS_TEST_CHECK_SURFACE_H

#include "solid-fixtures.h"
#include <convert/csg-polygon.h>
#include <surface/doctor/doctor.h>
#include <surface/mesh.h>

namespace XOS::TS::Test {

/**
 * @brief Rebuilds the result using the editing kernel and checks every stored edge and fan.
 * @param polygon Solid exported by the operation.
 * @param measure Expected counts collected independently from oriented face loops.
 * @return True for an empty solid or a closed halfedge mesh with matching element counts.
 */
inline bool CheckSurface(const CsgPolygon& polygon, const Measure& measure) {
    if (polygon.Empty()) {
        return measure.points_.empty() && measure.faces_ == 0;
    }
    auto mesh = Convert::PolygonConversion::ToMesh(&polygon);
    if (!mesh || mesh->VerticesCount() != measure.points_.size() ||
        mesh->EdgesCount() * 2 != measure.edges_.size() || mesh->FacesCount() != measure.faces_) {
        return false;
    }

    for (const auto vertex : mesh->Vertices()) {
        if (!mesh->IsManifold(vertex) || mesh->IsBoundary(vertex)) {
            return false;
        }
    }

    for (const auto edge : mesh->Edges()) {
        if (mesh->IsBoundary(edge)) {
            return false;
        }
    }

    return Surface::Doctor::Inspect(*mesh).IsClean();
}

/**
 * @brief Reconstructs every material region independently, without merging contact points.
 * @param parts Separate solids in clipping order.
 * @return True when every nonempty part has a closed fan at each vertex.
 */
inline bool CheckParts(const std::vector<CsgPolygon>& parts) {
    for (const auto& part : parts) {
        Measure local;
        part.LoopAsMeshSoup(&local);
        if (part.Empty() || !CheckSurface(part, local) || local.degenerate_ || local.repeated_ ||
            local.Unpaired() || local.BrokenFans()) {
            return false;
        }
    }
    return true;
}

}

#endif
