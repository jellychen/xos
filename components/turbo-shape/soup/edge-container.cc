/**
 * @file edge-container.cc
 * @brief Edge container for polygon soup.
 */

#include "edge-container.h"

#include "soup.h"

namespace XOS::TS {

/**
 * @brief Initializes the soup edge container from the supplied parameters.
 * @param soup Polygon soup borrowed for the operation.
 * @param nonDirection Flag controlling non direction.
 */
SoupEdgeContainer::SoupEdgeContainer(const Soup* soup, bool nonDirection) {
    Statistics(soup, nonDirection);
}

/**
 * @brief Constructs the soup edge container from an existing instance.
 * @param other Instance to copy or compare.
 */
SoupEdgeContainer::SoupEdgeContainer(const SoupEdgeContainer& other) {
    operator=(other);
}

/**
 * @brief Transfers the soup edge container state from another instance.
 * @param other Instance whose contents can be moved.
 */
SoupEdgeContainer::SoupEdgeContainer(SoupEdgeContainer&& other) {
    operator=(std::move(other));
}

/**
 * @brief Assigns the supplied state to this instance.
 * @param other Source instance to copy.
 * @return Reference to the updated instance.
 */
SoupEdgeContainer& SoupEdgeContainer::operator=(const SoupEdgeContainer& other) {
    if (this != &other) {
        edges_ = other.edges_;
    }

    return *this;
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
SoupEdgeContainer& SoupEdgeContainer::operator=(SoupEdgeContainer&& other) {
    edges_ = std::move(other.edges_);
    return *this;
}

/**
 * @brief Checks whether the soup edge container contains no elements.
 * @return True when the active range is empty.
 */
bool SoupEdgeContainer::Empty() const {
    return edges_.empty();
}

/**
 * @brief Discards the current contents.
 */
void SoupEdgeContainer::Clear() {
    edges_.clear();
}

/**
 * @brief Reports the number of stored elements.
 * @return Number of stored elements.
 */
size_t SoupEdgeContainer::Count() const {
    return edges_.size();
}

/**
 * @brief Sorts the active range and removes duplicate entries.
 */
void SoupEdgeContainer::UniqueSort() {
    if (edges_.empty()) {
        return;
    }

    std::sort(edges_.begin(), edges_.end());

    auto iter = std::unique(edges_.begin(), edges_.end());
    if (iter != edges_.end()) {
        edges_.resize(std::distance(edges_.begin(), iter));
        edges_.shrink_to_fit();
    }
}

/**
 * @brief Checks whether the requested entry is present.
 * @param edge Edge to process.
 * @return True if the requested operation succeeds.
 */
bool SoupEdgeContainer::Exist(const SoupEdgeKey& edge) const {
    return Find(edge) >= 0;
}

/**
 * @brief Searches for the entry corresponding to the requested key.
 * @param edge Edge to process.
 * @return Computed int.
 */
int SoupEdgeContainer::Find(const SoupEdgeKey& edge) const {
    if (!edge.Valid()) {
        return -1;
    }

    /*
     * Notice:.
     */
    auto iter = std::lower_bound(edges_.begin(), edges_.end(), edge);
    if (edges_.end() == iter || *iter != edge) {
        return -1;
    }

    return std::distance(edges_.begin(), iter);
}

/**
 * @brief Searches for the entry corresponding to the requested key.
 * @param a First operand.
 * @param b Second operand.
 * @param nonDirection Flag controlling non direction.
 * @return Computed int.
 */
int SoupEdgeContainer::Find(uint32_t a, uint32_t b, bool nonDirection) const {
    return Find(SoupEdgeKey(a, b, nonDirection));
}

/**
 * @brief Retrieves the edge.
 * @param index Zero-based element index.
 * @return Borrowed edge reference, valid while the underlying storage is unchanged.
 * @throws std::out_of_range Index out of range.
 */
const SoupEdgeKey& SoupEdgeContainer::GetEdge(int index) const {
    if (index < 0 || index >= edges_.size()) {
        throw std::out_of_range("index out of range");
    }

    return edges_[index];
}

/**
 * @brief Adds a connection between the specified endpoints.
 * @param a First operand.
 * @param b Second operand.
 * @param nonDirection Flag controlling non direction.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupEdgeContainer::AddEdge(uint32_t a, uint32_t b, bool nonDirection) {
    return AddEdge(SoupEdgeKey(a, b, nonDirection));
}

/**
 * @brief Adds a connection between the specified endpoints.
 * @param edge Edge to process.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupEdgeContainer::AddEdge(const SoupEdgeKey& edge) {
    if (!edge.Valid()) {
        return false;
    }
    edges_.emplace_back(edge);
    return true;
}

/**
 * @brief Computes the statistics result for polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param nonDirection Flag controlling non direction.
 * @return True if the requested operation succeeds.
 */
bool SoupEdgeContainer::Statistics(const Soup* soup, bool nonDirection) {
    Clear();

    if (nullptr == soup || soup->Empty()) {
        return false;
    }

    const auto& facesIndices       = soup->faces_indices_;
    const auto& facesVerticesStart = soup->faces_vertices_start_;
    const auto& facesVerticesCount = soup->faces_vertices_count_;
    const auto  facesCount         = facesVerticesCount.Count();
    assert(facesCount > 0);
    auto hasFacesVerticesStart = !facesVerticesStart.Empty();

    size_t offset = 0;
    for (int i = 0; i < facesCount; ++i) {
        auto count = facesVerticesCount[i];

        if (hasFacesVerticesStart) {
            offset = facesVerticesStart[i];
        }

        for (int j = 0; j < count; ++j) {
            int a = facesIndices[offset + j];
            int b = facesIndices[offset + (j + 1) % count];

            AddEdge(a, b, nonDirection);
        }

        if (!hasFacesVerticesStart) {
            offset += count;
        }
    }

    UniqueSort();

    return true;
}

/**
 * @brief Provides the edges in storage or incident order.
 * @return Range borrowing the stored edges.
 */
const std::vector<SoupEdgeKey>& SoupEdgeContainer::Edges() const {
    return edges_;
}

}
