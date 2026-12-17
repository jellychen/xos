/**
 * @file soup-stitched-edges.cc
 * @brief Soup stitched edges for polygon soup.
 */

#include "soup-stitched-edges.h"

namespace XOS::TS {

/**
 * @brief Constructs the soup stitched edges from an existing instance.
 * @param other Instance to copy or compare.
 */
SoupStitchedEdges::SoupStitchedEdges(const SoupStitchedEdges& other) {
    operator=(other);
}

/**
 * @brief Transfers the soup stitched edges state from another instance.
 * @param other Instance whose contents can be moved.
 */
SoupStitchedEdges::SoupStitchedEdges(SoupStitchedEdges&& other) {
    operator=(std::move(other));
}

/**
 * @brief Assigns the supplied state to this instance.
 * @param other Source instance to copy.
 * @return Reference to the updated instance.
 */
SoupStitchedEdges& SoupStitchedEdges::operator=(const SoupStitchedEdges& other) {
    if (this == &other) {
        return *this;
    }
    edges_ = other.edges_;
    return *this;
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
SoupStitchedEdges& SoupStitchedEdges::operator=(SoupStitchedEdges&& other) {
    edges_ = std::move(other.edges_);
    return *this;
}

/**
 * @brief Checks whether the soup stitched edges contains no elements.
 * @return True when the active range is empty.
 */
bool SoupStitchedEdges::Empty() const {
    return edges_.empty();
}

/**
 * @brief Reports the number of stored elements.
 * @return Number of stored elements.
 */
size_t SoupStitchedEdges::Count() const {
    return edges_.size();
}

/**
 * @brief Discards the current contents.
 */
void SoupStitchedEdges::Clear() {
    edges_.clear();
}

/**
 * @brief Inserts the supplied entry into the current collection.
 * @param a First operand.
 * @param b Second operand.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupStitchedEdges::Add(uint32_t a, uint32_t b) {
    if (a == b) {
        return false;
    }

    SoupEdgeKey edge(a, b, true);
    if (edges_.end() == edges_.find(edge)) {
        edges_.emplace(edge);
    }

    return true;
}

/**
 * @brief Computes the del result for polygon soup.
 * @param a First operand.
 * @param b Second operand.
 * @return True if the requested operation succeeds.
 */
bool SoupStitchedEdges::Del(uint32_t a, uint32_t b) {
    if (a == b) {
        return false;
    }

    SoupEdgeKey edge(a, b, true);
    return edges_.erase(edge) > 0;
}

}
