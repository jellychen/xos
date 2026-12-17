/**
 * @file soup-uv-vertex-3d.h
 * @brief Soup uv vertex 3d for polygon soup.
 */

#ifndef TS_SOUP_SOUP_UV_VERTEX_3D_H
#define TS_SOUP_SOUP_UV_VERTEX_3D_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "soup.h"

namespace XOS::TS {

/**
 * @brief Soup UV vertex3D for polygon soup.
 */
class SoupUVVertex3D final {
public:

    /**
     * @brief Initializes the soup UV vertex3D with its default state.
     */
    SoupUVVertex3D() = default;

    /**
     * @brief Constructs the soup UV vertex3D from an existing instance.
     * @param other Instance to copy or compare.
     */
    SoupUVVertex3D(const SoupUVVertex3D& other);

    /**
     * @brief Transfers the soup UV vertex3D state from another instance.
     * @param other Instance whose contents can be moved.
     */
    SoupUVVertex3D(SoupUVVertex3D&& other);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    SoupUVVertex3D& operator=(const SoupUVVertex3D& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    SoupUVVertex3D& operator=(SoupUVVertex3D&& other);

    /**
     * @brief Builds the soup UV vertex3D from the current inputs.
     * @param soup Borrowed polygon soup.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Build(const Soup& soup);

    /**
     * @brief Provides the ordered control points.
     * @return Borrowed points reference, valid while the underlying storage is unchanged.
     */
    const std::vector<glm::vec3>& Points() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Checks whether the soup UV vertex3D contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

private:

    /**
     * @brief Point coordinates in model space.
     */
    std::vector<glm::vec3> points_;
};

}

#endif
