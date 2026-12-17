/**
 * @file edge-cyclic-selector.h
 * @brief Edge cyclic selector for halfedge mesh.
 */

#ifndef TS_SURFACE_PICKER_EDGE_CYCLIC_SELECTOR_H
#define TS_SURFACE_PICKER_EDGE_CYCLIC_SELECTOR_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Edge cyclic selector for halfedge connectivity.
 */
class EdgeCyclicSelector final : XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the edge cyclic selector from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     */
    EdgeCyclicSelector(Mesh* mesh);

    /**
     * @brief Provides the edges in storage or incident order.
     * @return Range borrowing the stored edges.
     */
    const std::vector<Edge>& Edges() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Computes the select result for halfedge connectivity.
     * @param edge Edge to process.
     * @return True if the requested operation succeeds.
     */
    bool Select(const Edge& edge);

private:

    /**
     * @brief Edges in storage order.
     */
    std::vector<Edge> edges_;

    /**
     * @brief Surface mesh used by the current operation.
     */
    Mesh* mesh_ = nullptr;
};

}

#endif
