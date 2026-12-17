/**
 * @file op-ringcut.cc
 * @brief Op ringcut for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::EdgeOps {

namespace {

/**
 * @brief Applies the count edges of face operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param h Halfedge handle in the active mesh.
 * @return Count edges of face.
 */
size_t CountEdgesOfFace(Mesh* mesh, const Halfedge h) {
    assert(mesh && mesh->IsValid(h) && !mesh->IsDeleted(h));

    /*
     * Count the number of face halfedges.
     */
    size_t faceHalfedgesCount = 1;
    auto   ht                 = h;
    while (true) {
        /*
         * Get the next halfedge.
         */
        ht = mesh->NextHalfedge(ht);

        if (ht == h) {
            break;
        }

        /*
         * Increment the number of face halfedges.
         */
        faceHalfedgesCount++;
    }

    return faceHalfedgesCount;
}

/**
 * @brief Applies the center position of halfedge operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param h Halfedge handle in the active mesh.
 * @return Center position of halfedge.
 */
glm::vec3 CenterPositionOfHalfedge(Mesh* mesh, const Halfedge h) {
    assert(mesh && mesh->IsValid(h) && !mesh->IsDeleted(h));

    auto v0 = ToGLM(mesh->GetPosition(mesh->ToVertex(h)));

    auto v1 = ToGLM(mesh->GetPosition(mesh->ToVertex(mesh->OppositeHalfedge(h))));

    return 0.5f * (v0 + v1);
}

}

/**
 * @brief Applies the ring cut operation to the current selection.
 * @param edge Edge to process.
 * @param context Shared operation ringcut context handle.
 * @return Ring cut.
 */
Halfedge OP::RingCut(const Edge edge, std::shared_ptr<OPRingcutContext> context) {
    assert(mesh_);

    if (!mesh_ || !mesh_->IsValid(edge) || mesh_->IsDeleted(edge)) {
        return {};
    }

    auto h0 = mesh_->GetHalfedge(edge, 0);
    auto h1 = mesh_->GetHalfedge(edge, 1);

    bool success = false;

    bool edgeIsCenterSplit = false;

    std::vector<Edge> newInsertEdges;

    do {
        if (mesh_->IsBoundary(h0)) {
            break;
        }

        auto edgesCount = CountEdgesOfFace(mesh_.get(), h0);

        if (edgesCount % 2 == 1) {
            break;
        }

        h0 = CenterSplitSlant(h0);

        h1 = mesh_->OppositeHalfedge(mesh_->NextHalfedge(h0));

        edgeIsCenterSplit = true;

        auto current = h0;

        while (true) {
            if (mesh_->IsBoundary(current)) {
                break;
            }

            if (mesh_->GetFace(current) == mesh_->GetFace(h1)) {
                auto edgesCount = CountEdgesOfFace(mesh_.get(), current);

                if (edgesCount % 2 != 0) {
                    return success ? h0 : Halfedge();
                }

                auto hn = mesh_->NextNHalfedge(current, edgesCount / 2);

                auto newH = mesh_->InsertEdge(hn, current);

                newInsertEdges.emplace_back(mesh_->GetEdge(newH));

                success = true;

                return h0;
            }

            auto edgesCount = CountEdgesOfFace(mesh_.get(), current);

            if (edgesCount % 2 == 0) {
                break;
            }

            auto hn = mesh_->NextNHalfedge(current, edgesCount / 2 + 1);

            hn = CenterSplitSlant(hn);

            auto hnOpposite = mesh_->OppositeHalfedge(mesh_->NextHalfedge(hn));

            auto newH = mesh_->InsertEdge(hn, current);

            newInsertEdges.emplace_back(mesh_->GetEdge(newH));

            success = true;

            current = hnOpposite;
        }
    } while (0);

    do {
        if (mesh_->IsBoundary(h1)) {
            break;
        }

        auto edgesCount = CountEdgesOfFace(mesh_.get(), h1);

        if (edgeIsCenterSplit) {
            if (edgesCount % 2 == 0) {
                break;
            }
        } else {
            if (edgesCount % 2 == 1) {
                break;
            }

            h1 = CenterSplitSlant(h1);
        }

        auto current = h1;

        while (true) {
            if (mesh_->IsBoundary(current)) {
                break;
            }

            auto edgesCount = CountEdgesOfFace(mesh_.get(), current);

            if (edgesCount % 2 == 0) {
                break;
            }

            auto hn = mesh_->NextNHalfedge(current, edgesCount / 2 + 1);

            hn = CenterSplitSlant(hn);

            auto hnOpposite = mesh_->OppositeHalfedge(mesh_->NextHalfedge(hn));

            auto newH = mesh_->InsertEdge(hn, current);

            newInsertEdges.emplace_back(mesh_->GetEdge(newH));

            success = true;

            current = hnOpposite;
        }
    } while (0);

    return success ? h0 : Halfedge();
}

}
