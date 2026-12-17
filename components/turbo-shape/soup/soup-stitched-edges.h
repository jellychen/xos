/**
 * @file soup-stitched-edges.h
 * @brief Soup stitched edges for polygon soup.
 */

#ifndef TS_SOUP_SOUP_STITCHED_EDGES_H
#define TS_SOUP_SOUP_STITCHED_EDGES_H

#include "base/require.h"
#include "base/containers/flat-set.h"
#include "span/x-item.h"
#include "span/x-item-scaleable-container.h"
#include "edge.h"

namespace XOS::TS {

/**
 * @brief Maintains an ordered set of undirected seam edges.
 */
class SoupStitchedEdges final {
public:

    /**
     * @brief Initializes the soup stitched edges with its default state.
     */
    SoupStitchedEdges() = default;

    /**
     * @brief Constructs the soup stitched edges from an existing instance.
     * @param other Instance to copy or compare.
     */
    SoupStitchedEdges(const SoupStitchedEdges& other);

    /**
     * @brief Transfers the soup stitched edges state from another instance.
     * @param other Instance whose contents can be moved.
     */
    SoupStitchedEdges(SoupStitchedEdges&& other);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    SoupStitchedEdges& operator=(const SoupStitchedEdges& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    SoupStitchedEdges& operator=(SoupStitchedEdges&& other);

    /**
     * @brief Checks whether the soup stitched edges contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Reports the number of stored elements.
     * @return Number of stored elements.
     */
    size_t Count() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Inserts the supplied entry into the current collection.
     * @param a First operand.
     * @param b Second operand.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Add(uint32_t a, uint32_t b);

    /**
     * @brief Computes the del result for polygon soup.
     * @param a First operand.
     * @param b Second operand.
     * @return True if the requested operation succeeds.
     */
    bool Del(uint32_t a, uint32_t b);

    /**
     * @brief Provides the edges in storage or incident order.
     * @return Range borrowing the stored edges.
     */
    const Base::FlatSet<SoupEdgeKey>& Edges() const {
        return edges_;
    }

private:

    /**
     * @brief Edges in storage order.
     */
    Base::FlatSet<SoupEdgeKey> edges_;
};

}

#endif
