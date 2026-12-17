/**
 * @file soup-uv-vertex-2d.h
 * @brief Soup uv vertex 2d for polygon soup.
 */

#ifndef TS_SOUP_SOUP_UV_VERTEX_2D_H
#define TS_SOUP_SOUP_UV_VERTEX_2D_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "soup.h"

namespace XOS::TS {

/**
 * @brief Soup UV vertex2D for polygon soup.
 */
class SoupUVVertex2D final {
public:

    /**
     * @brief Initializes the soup UV vertex2D with its default state.
     */
    SoupUVVertex2D() = default;

    /**
     * @brief Constructs the soup UV vertex2D from an existing instance.
     * @param other Instance to copy or compare.
     */
    SoupUVVertex2D(const SoupUVVertex2D& other);

    /**
     * @brief Transfers the soup UV vertex2D state from another instance.
     * @param other Instance whose contents can be moved.
     */
    SoupUVVertex2D(SoupUVVertex2D&& other);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    SoupUVVertex2D& operator=(const SoupUVVertex2D& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    SoupUVVertex2D& operator=(SoupUVVertex2D&& other);

    /**
     * @brief Builds the soup UV vertex2D from the current inputs.
     * @param soup Borrowed polygon soup.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Build(const Soup& soup);

    /**
     * @brief Provides the ordered control points.
     * @return Borrowed points reference, valid while the underlying storage is unchanged.
     */
    const std::vector<glm::vec2>& Points() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Checks whether the soup UV vertex2D contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

private:

    /**
     * @brief Point coordinates in model space.
     */
    std::vector<glm::vec2> points_;
};

}

#endif
