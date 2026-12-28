/**
 * @file graph.h
 * @brief Collects undirected skeleton edges and editable sections.
 */

#ifndef TS_SKIN_GRAPH_H
#define TS_SKIN_GRAPH_H

#include "node.h"

#include <cstdint>
#include <vector>

namespace XOS::TS::Skin {

/**
 * @brief Owns an indexed graph. Construction order selects the initial frame of each component.
 */
struct Graph {
    /**
     * @brief Editable sections in insertion order.
     */
    std::vector<Node> nodes_;

    /**
     * @brief Unordered endpoint pairs. Repeated edges and isolated nodes fail validation.
     */
    std::vector<glm::uvec2> edges_;

    /**
     * @brief Appends a square section.
     * @param position Section center.
     * @param radius Positive half width in model units.
     * @return Stable index until the node array is reordered.
     * @throws std::length_error If no more node indices are available.
     */
    uint32_t Add(const glm::dvec3& position, double radius);

    /**
     * @brief Appends a rectangular section.
     * @param position Section center.
     * @param radius Positive half widths along the two local axes.
     * @return Stable index until the node array is reordered.
     * @throws std::length_error If no more node indices are available.
     */
    uint32_t Add(const glm::dvec3& position, glm::dvec2 radius);

    /**
     * @brief Records an undirected edge for validation at build time.
     * @param a First node index.
     * @param b Distinct second node index.
     */
    void Connect(uint32_t a, uint32_t b);
};

}

#endif
