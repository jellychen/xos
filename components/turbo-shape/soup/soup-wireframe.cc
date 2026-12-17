/**
 * @file soup-wireframe.cc
 * @brief Soup wireframe for polygon soup.
 */

#include "soup-wireframe.h"

#include "edge-container.h"

namespace XOS::TS {

/**
 * @brief Transfers the soup wireframe state from another instance.
 * @param other Instance whose contents can be moved.
 */
SoupWireframe::SoupWireframe(SoupWireframe&& other) {
    operator=(std::move(other));
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
SoupWireframe& SoupWireframe::operator=(SoupWireframe&& other) {
    edges_ = std::move(other.edges_);
    return *this;
}

/**
 * @brief Checks whether the soup wireframe contains no elements.
 * @return True when the active range is empty.
 */
bool SoupWireframe::Empty() const {
    return edges_.empty();
}

/**
 * @brief Discards the current contents.
 */
void SoupWireframe::Clear() {
    edges_.clear();
}

/**
 * @brief Provides the edges in storage or incident order.
 * @return Range borrowing the stored edges.
 */
const std::vector<glm::vec3>& SoupWireframe::Edges() const {
    return edges_;
}

/**
 * @brief Builds the soup wireframe from the current inputs.
 * @param soup Polygon soup borrowed for the operation.
 */
void SoupWireframe::Build(Soup* soup) {
    Clear();

    if (!soup || soup->Empty()) {
        return;
    }

    SoupEdgeContainer ec(soup, true);
    for (const auto& edge : ec.Edges()) {
        edges_.emplace_back(soup->GetPosition(edge.a_));
        edges_.emplace_back(soup->GetPosition(edge.b_));
    }
}

}
