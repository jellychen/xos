/**
 * @file network.h
 * @brief Indexes oriented ports in contiguous adjacency ranges.
 */

#ifndef TS_SKIN_NETWORK_H
#define TS_SKIN_NETWORK_H

#include "graph.h"

#include <memory_resource>
#include <span>

namespace XOS::TS::Skin::Detail {

/**
 * @brief Stores one end of an edge. Consecutive even and odd indices are twins.
 */
struct Port {
    /**
     * @brief Outward unit direction from the owning node.
     */
    glm::dvec3 axis_;

    /**
     * @brief Unit section axis transported along a spanning forest.
     */
    glm::dvec3 across_;

    /**
     * @brief Index of the neighboring skeleton node.
     */
    uint32_t neighbor_;

    /**
     * @brief First of four consecutive mesh vertices for this section.
     */
    uint32_t ring_ = 0;

    /**
     * @brief Set on the second use of a shared bend ring.
     */
    bool reverse_ = false;
};

/**
 * @brief Borrows a graph and a single build arena for all edge incidence tables.
 */
class Network {
public:

    /**
     * @brief Binds the skeleton and allocator for a single build.
     * @param graph Stable source geometry.
     * @param memory Non-null allocator that outlives this index.
     */
    Network(const Graph& graph, std::pmr::memory_resource* memory);

    /**
     * @brief Checks dimensions, indexes the graph and transports frames.
     * @return False on invalid geometry or connectivity.
     */
    [[nodiscard]] bool Prepare();

    /**
     * @brief Returns indices of all ports outgoing from one node.
     * @param node Valid source node index.
     * @return Borrowed contiguous port IDs, valid for the remaining build.
     */
    [[nodiscard]] std::span<const uint32_t> Incident(uint32_t node) const noexcept;

    /**
     * @brief Input sections and endpoint indices.
     */
    const Graph& graph_;

    /**
     * @brief Two directed ports per input edge.
     */
    std::pmr::vector<Port> ports_;

    /**
     * @brief Number of independent skeleton components found during traversal.
     */
    size_t components_ = 0;

private:

    /**
     * @brief First incident index for every node, followed by the end sentinel.
     */
    std::pmr::vector<uint32_t> offsets_;

    /**
     * @brief Directed edge IDs grouped by their origin.
     */
    std::pmr::vector<uint32_t> indices_;
};

}

#endif
