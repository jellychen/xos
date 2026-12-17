/**
 * @file heap-interface.h
 * @brief Heap interface used by decimation.
 */

#ifndef TS_SURFACE_ALGORITHMS_HEAP_INTERFACE_H
#define TS_SURFACE_ALGORITHMS_HEAP_INTERFACE_H

#include "decimation.h"
#include "misc.h"
#include "normals.h"

namespace XOS::TS::Surface::Detail {

/**
 * @brief Heap interface for halfedge connectivity.
 */
class HeapInterface {
public:

    /**
     * @brief Initializes the heap interface from the supplied parameters.
     * @param prio Prio.
     * @param pos Pos.
     */
    HeapInterface(VertexProperty<float> prio, VertexProperty<int> pos) : prio_(prio), pos_(pos) {
    }

    /**
     * @brief Orders the supplied entries by increasing priority.
     * @param v0 First vertex.
     * @param v1 Second vertex.
     * @return True if the requested operation succeeds.
     */
    bool Less(Vertex v0, Vertex v1) {
        return prio_[v0] < prio_[v1];
    }

    /**
     * @brief Orders the supplied entries by decreasing priority.
     * @param v0 First vertex.
     * @param v1 Second vertex.
     * @return True if the requested operation succeeds.
     */
    bool Greater(Vertex v0, Vertex v1) {
        return prio_[v0] > prio_[v1];
    }

    /**
     * @brief Retrieves the heap position.
     * @param v Vertex handle in the active mesh.
     * @return Heap position.
     */
    int GetHeapPosition(Vertex v) {
        return pos_[v];
    }

    /**
     * @brief Updates the heap position.
     * @param v Vertex handle in the active mesh.
     * @param pos Pos.
     */
    void SetHeapPosition(Vertex v, int pos) {
        pos_.Set(v, pos);
    }

private:

    /**
     * @brief Prio.
     */
    VertexProperty<float> prio_;

    /**
     * @brief Pos.
     */
    VertexProperty<int> pos_;
};
}

#endif
