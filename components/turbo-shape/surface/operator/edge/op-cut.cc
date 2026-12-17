/**
 * @file op-cut.cc
 * @brief Inserts connected plane sections into polygon faces without removing either side.
 */

#include "op.h"

#include "op-cut-context.h"

#include <unordered_map>

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Splits shared edges once and joins section endpoints inside their source polygons.
 * @param plane Section plane in model coordinates.
 * @return True after committing a complete cut. A miss or invalid chord leaves the mesh intact.
 */
bool OP::Cut(const Math3D::Plane& plane) {
    if (!mesh_ || !std::isfinite(plane.GetDistance()) || !(glm::length(plane.GetNormal()) > 0)) {
        return false;
    }

    /*
     * Always intersect the source mesh. Mutating a separate version keeps the
     * original edge handles valid while adjacent polygons consult the same cut.
     */
    auto                                  working = mesh_->MakeSnapshot();
    std::unordered_map<IndexType, Vertex> splits;
    const auto                            resolve = [&](const Detail::CutPoint& endpoint) {
        if (endpoint.vertex_.IsValid()) {
            return endpoint.vertex_;
        }
        const auto edge           = endpoint.edge_;
        const auto [it, inserted] = splits.try_emplace(edge.Index());
        if (inserted) {
            const auto& p = endpoint.position_;
            it->second    = working->AddVertex(p.x, p.y, p.z);
            working->InsertVertex(edge, it->second);
        }
        return it->second;
    };

    std::vector<Detail::Section> sections;
    std::vector<Face>            pieces;
    bool                         changed = false;
    for (const auto face : mesh_->Faces()) {
        if (!Detail::SliceFace(*mesh_, face, plane, sections)) {
            continue;
        }
        pieces.assign(1, face);
        for (const auto& segment : sections) {
            const auto a = resolve(segment[0]);
            const auto b = resolve(segment[1]);
            if (a == b || working->FindHalfedge(a, b).IsValid()) {
                return false;
            }

            /*
             * Earlier chords may have placed this interval in either child.
             * Search only descendants of the original face.
             */
            Halfedge chord;
            for (const auto piece : pieces) {
                chord = working->InsertEdge(piece, a, b);
                if (chord.IsValid()) {
                    break;
                }
            }
            if (!chord.IsValid()) {
                return false;
            }
            pieces.push_back(working->GetFace(working->OppositeHalfedge(chord)));
            changed = true;
        }
    }
    return changed && mesh_->TryCommit(*working);
}

}
