/**
 * @file edge-cyclic-selector.cc
 * @brief Edge cyclic selector for halfedge mesh.
 */

#include "edge-cyclic-selector.h"

namespace XOS::TS::Surface {

/**
 * @brief Initializes the edge cyclic selector from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 * @throws std::invalid_argument Mesh is invalid.
 */
EdgeCyclicSelector::EdgeCyclicSelector(Mesh* mesh) : mesh_(mesh) {
    if (!mesh_) {
        throw std::invalid_argument("mesh is invalid");
    }
}

/**
 * @brief Provides the edges in storage or incident order.
 * @return Range borrowing the stored edges.
 */
const std::vector<Edge>& EdgeCyclicSelector::Edges() const {
    return edges_;
}

/**
 * @brief Discards the current contents.
 */
void EdgeCyclicSelector::Clear() {
    edges_.clear();
}

/**
 * @brief Computes the select result for halfedge connectivity.
 * @param edge Edge to process.
 * @return True if the requested operation succeeds.
 */
bool EdgeCyclicSelector::Select(const Edge& edge) {
    Clear();

    if (!mesh_->IsValid(edge)) {
        return false;
    }

    if (mesh_->IsBoundary(edge)) {
        Surface::Halfedge h;
        auto              h0 = mesh_->GetHalfedge(edge, 0);
        auto              h1 = mesh_->GetHalfedge(edge, 1);
        if (mesh_->IsBoundary(h0)) {
            h = h0;
        } else {
            h = h1;
        }

        auto current = h;
        while (true) {
            edges_.emplace_back(mesh_->GetEdge(current));

            auto next = mesh_->NextHalfedge(current);
            if (next == h) {
                break;
            } else {
                current = next;
            }
        }
    } else {
        edges_.emplace_back(edge);

        do {
            auto h0 = mesh_->GetHalfedge(edge, 0);
            auto c0 = h0;
            while (true) {
                auto target = mesh_->Target(c0);
                auto c      = mesh_->Valence(target);
                if (1 == c % 2) {
                    break;
                }

                if (mesh_->IsBoundary(target)) {
                    break;
                }

                c0 = mesh_->NextHalfedge(c0);
                for (int i = 0; i < c / 2 - 1; ++i) {
                    c0 = mesh_->OppositeHalfedge(c0);
                    c0 = mesh_->NextHalfedge(c0);
                }

                if (c0 == h0) {
                    break;
                }

                edges_.emplace_back(mesh_->GetEdge(c0));
            }

            if (c0 == h0) {
                break;
            }

            auto h1 = mesh_->GetHalfedge(edge, 1);
            auto c1 = h1;
            while (true) {
                auto target = mesh_->Target(c1);
                auto c      = mesh_->Valence(target);
                if (1 == c % 2) {
                    break;
                }

                if (mesh_->IsBoundary(target)) {
                    break;
                }

                c1 = mesh_->NextHalfedge(c1);
                for (int i = 0; i < c / 2 - 1; ++i) {
                    c1 = mesh_->OppositeHalfedge(c1);
                    c1 = mesh_->NextHalfedge(c1);
                }

                if (c1 == h1) {
                    break;
                }

                edges_.emplace_back(mesh_->GetEdge(c1));
            }

        } while (0);
    }

    return true;
}

}
