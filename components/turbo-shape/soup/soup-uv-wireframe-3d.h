/**
 * @file soup-uv-wireframe-3d.h
 * @brief Soup uv wireframe 3d for polygon soup.
 */

#ifndef TS_SOUP_SOUP_UV_WIREFRAME_3D_H
#define TS_SOUP_SOUP_UV_WIREFRAME_3D_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "soup.h"

namespace XOS::TS {

/**
 * @brief Soup UV wireframe3D for polygon soup.
 */
class SoupUVWireframe3D final {
public:

    /**
     * @brief Initializes the soup UV wireframe3D with its default state.
     */
    SoupUVWireframe3D() = default;

    /**
     * @brief Constructs the soup UV wireframe3D from an existing instance.
     * @param other Instance to copy or compare.
     */
    SoupUVWireframe3D(const SoupUVWireframe3D& other);

    /**
     * @brief Transfers the soup UV wireframe3D state from another instance.
     * @param other Instance whose contents can be moved.
     */
    SoupUVWireframe3D(SoupUVWireframe3D&& other);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    SoupUVWireframe3D& operator=(const SoupUVWireframe3D& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    SoupUVWireframe3D& operator=(SoupUVWireframe3D&& other);

    /**
     * @brief Builds the soup UV wireframe3D from the current inputs.
     * @param soup Borrowed polygon soup.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Build(const Soup& soup);

    /**
     * @brief Retrieves the lines points of the soup UV wireframe3D.
     * @return Borrowed lines points reference, valid while the underlying storage is unchanged.
     */
    const std::vector<glm::vec3>& LinesPoints() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Checks whether the soup UV wireframe3D contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

private:

    /**
     * @brief Lines points in storage order.
     */
    std::vector<glm::vec3> lines_points_;
};

}

#endif
