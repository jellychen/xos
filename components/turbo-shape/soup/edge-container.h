/**
 * @file edge-container.h
 * @brief Edge container for polygon soup.
 */

#ifndef TS_SOUP_EDGE_CONTAINER_H
#define TS_SOUP_EDGE_CONTAINER_H

#include "base/require.h"
#include "edge.h"

namespace XOS::TS {

class Soup;

/**
 * @brief Soup edge container for polygon soup.
 */
class SoupEdgeContainer final {
public:

    /**
     * @brief Initializes the soup edge container with its default state.
     */
    SoupEdgeContainer() = default;

    /**
     * @brief Initializes the soup edge container from the supplied parameters.
     * @param soup Polygon soup borrowed for the operation.
     * @param nonDirection Flag controlling non direction.
     */
    SoupEdgeContainer(const Soup* soup, bool nonDirection = false);

    /**
     * @brief Constructs the soup edge container from an existing instance.
     * @param other Instance to copy or compare.
     */
    SoupEdgeContainer(const SoupEdgeContainer& other);

    /**
     * @brief Transfers the soup edge container state from another instance.
     * @param other Instance whose contents can be moved.
     */
    SoupEdgeContainer(SoupEdgeContainer&& other);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    SoupEdgeContainer& operator=(const SoupEdgeContainer& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    SoupEdgeContainer& operator=(SoupEdgeContainer&& other);

    /**
     * @brief Checks whether the soup edge container contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Reports the number of stored elements.
     * @return Number of stored elements.
     */
    size_t Count() const;

    /**
     * @brief Checks whether the requested entry is present.
     * @param edge Edge to process.
     * @return True if the requested operation succeeds.
     */
    bool Exist(const SoupEdgeKey& edge) const;

    /**
     * @brief Searches for the entry corresponding to the requested key.
     * @param edge Edge to process.
     * @return Computed int.
     */
    int Find(const SoupEdgeKey& edge) const;

    /**
     * @brief Searches for the entry corresponding to the requested key.
     * @param a First operand.
     * @param b Second operand.
     * @param nonDirection Flag controlling non direction.
     * @return Computed int.
     */
    int Find(uint32_t a, uint32_t b, bool nonDirection = false) const;

    /**
     * @brief Retrieves the edge.
     * @param index Zero-based element index.
     * @return Borrowed edge reference, valid while the underlying storage is unchanged.
     */
    const SoupEdgeKey& GetEdge(int index) const;

    /**
     * @brief Computes the statistics result for polygon soup.
     * @param soup Polygon soup borrowed for the operation.
     * @param nonDirection Flag controlling non direction.
     * @return True if the requested operation succeeds.
     */
    bool Statistics(const Soup* soup, bool nonDirection);

    /**
     * @brief Provides the edges in storage or incident order.
     * @return Range borrowing the stored edges.
     */
    const std::vector<SoupEdgeKey>& Edges() const;

private:

    /**
     * @brief Sorts the active range and removes duplicate entries.
     */
    void UniqueSort();

    /**
     * @brief Adds a connection between the specified endpoints.
     * @param a First operand.
     * @param b Second operand.
     * @param nonDirection Flag controlling non direction.
     * @return True on success, false if the input or operation is invalid.
     */
    bool AddEdge(uint32_t a, uint32_t b, bool nonDirection = false);

    /**
     * @brief Adds a connection between the specified endpoints.
     * @param edge Edge to process.
     * @return True on success, false if the input or operation is invalid.
     */
    bool AddEdge(const SoupEdgeKey& edge);

    /**
     * @brief Edges in storage order.
     */
    std::vector<SoupEdgeKey> edges_;
};

}

#endif
