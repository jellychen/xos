/**
 * @file op-break-through.cc
 * @brief Op break through for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::UVOps {

/**
 * @brief Opens the marked seams by splitting incident vertex fans.
 * @return True if the requested operation succeeds.
 */
bool OP::BreakThrough() {
    assert(mesh_);

    if (!has_stitched_) {
        return false;
    }

    for (const auto& v : mesh_->Vertices()) {
        BreakThrough(v);
    }

    return true;
}

/**
 * @brief Opens the marked seams by splitting incident vertex fans.
 * @param v Vertex handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool OP::BreakThrough(const Vertex v) {
    assert(mesh_);

    if (!has_stitched_ || !mesh_->Available(v) || mesh_->IsIsolated(v)) {
        return false;
    }

    std::queue<Vertex> cache;
    cache.push(v);

    while (!cache.empty()) {
        auto current = cache.front();
        cache.pop();

        while (1) {
            auto h    = mesh_->GetHalfedge(current);
            auto hCur = h;

            Halfedge h0;
            Halfedge h1;

            int findHCount = 0;

            while (1) {
                auto e = mesh_->GetEdge(hCur);
                if (mesh_->IsBoundary(e) || edge_stitched_[e]) {
                    if (0 == findHCount) {
                        h0 = hCur;
                        findHCount++;
                    } else if (1 == findHCount) {
                        h1 = hCur;
                        findHCount++;
                    } else {
                        break;
                    }
                }

                auto next = mesh_->NextHalfedge(mesh_->OppositeHalfedge(hCur));
                if (next == h) {
                    break;
                } else {
                    hCur = next;
                }
            }

            if (findHCount < 2) {
                break;
            }

            /*
             * Reset.
             */
            findHCount = 0;

            auto v = mesh_->BreakThrough(current, h0, h1);
            if (current == v) {
                break;
            } else {
                auto idx = vertex_related_[current];
                if (idx < 0) {
                    vertex_related_.Set(v, current.Index());
                } else {
                    vertex_related_.Set(v, idx);
                }
                cache.push(v);
            }

            auto next = mesh_->NextHalfedge(mesh_->OppositeHalfedge(hCur));
            if (next == h) {
                break;
            } else {
                hCur = next;
            }
        }
    }

    return true;
}

}
