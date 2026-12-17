/**
 * @file op-holes.cc
 * @brief Op holes for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::StatisticsOps {

/**
 * @brief Retrieves the holes of the statistics editing operation.
 * @return Holes.
 */
std::vector<Halfedge> OP::Holes() const {
    if (!mesh_) {
        return {};
    }

    std::set<Halfedge> hs;

    for (auto h : mesh_->Halfedges()) {
        if (mesh_->IsBoundary(h)) {
            hs.insert(h);
        }
    }

    std::vector<Halfedge> halfedges;

    while (!hs.empty()) {
        auto iter = hs.begin();
        auto h    = *iter;
        hs.erase(iter);
        halfedges.emplace_back(h);

        auto current = mesh_->NextHalfedge(h);
        while (true) {
            auto iter = hs.find(current);
            assert(hs.end() != iter);
            hs.erase(iter);
            current = mesh_->NextHalfedge(current);
            if (h == current) {
                break;
            }
        }
    }

    return halfedges;
}

}
