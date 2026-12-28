/**
 * @file graph.cc
 * @brief Appends indexed skeleton sections and undirected connections.
 */

#include "graph.h"

#include <stdexcept>

namespace XOS::TS::Skin {

/**
 * @brief Appends a square section.
 * @param position Section center.
 * @param radius Positive half width in model units.
 * @return Stable index until the node array is reordered.
 * @throws std::length_error If no more node indices are available.
 */
uint32_t Graph::Add(const glm::dvec3& position, double radius) {
    return Add(position, glm::dvec2(radius));
}

/**
 * @brief Appends a rectangular section.
 * @param position Section center.
 * @param radius Positive half widths along the two local axes.
 * @return Stable index until the node array is reordered.
 * @throws std::length_error If no more node indices are available.
 */
uint32_t Graph::Add(const glm::dvec3& position, glm::dvec2 radius) {
    if (nodes_.size() >= UINT32_MAX) {
        throw std::length_error("Too many skin nodes");
    }
    nodes_.push_back({position, radius});
    return static_cast<uint32_t>(nodes_.size() - 1);
}

/**
 * @brief Records an undirected edge for validation at build time.
 * @param a First node index.
 * @param b Distinct second node index.
 */
void Graph::Connect(uint32_t a, uint32_t b) {
    edges_.emplace_back(a, b);
}

}
