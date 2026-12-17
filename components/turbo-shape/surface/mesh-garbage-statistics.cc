/**
 * @file mesh-garbage-statistics.cc
 * @brief Mesh garbage statistics for halfedge mesh.
 */

#include "mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Counts deleted elements available for recycling.
 * @param recycler Recycler.
 */
void Mesh::GarbageStatistics(Recycler* recycler) {
    if (!recycler || !has_garbage_) {
        return;
    }

    if (deleted_vertices_ > 0) {
        for (int i = 0; i < vprops_.size(); ++i) {
            if (vdeleted_[Vertex(i)]) {
                recycler->AddVertex(Vertex(i));
            }
        }
    }

    if (deleted_edges_ > 0) {
        for (int i = 0; i < eprops_.size(); ++i) {
            if (edeleted_[Edge(i)]) {
                recycler->AddEdge(Edge(i));
            }
        }
    }

    if (deleted_faces_ > 0) {
        for (int i = 0; i < fprops_.size(); ++i) {
            if (fdeleted_[Face(i)]) {
                recycler->AddFace(Face(i));
            }
        }
    }
}

}
