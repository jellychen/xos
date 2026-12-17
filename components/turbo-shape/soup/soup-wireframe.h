/**
 * @file soup-wireframe.h
 * @brief Soup wireframe for polygon soup.
 */

#ifndef TS_SOUP_SOUP_WIREFRAME_H
#define TS_SOUP_SOUP_WIREFRAME_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/containers/noncopyable.h"
#include "soup.h"

namespace XOS::TS {

/**
 * @brief Soup wireframe for polygon soup.
 */
class SoupWireframe final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup wireframe with its default state.
     */
    SoupWireframe() = default;

    /**
     * @brief Transfers the soup wireframe state from another instance.
     * @param other Instance whose contents can be moved.
     */
    SoupWireframe(SoupWireframe&& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    SoupWireframe& operator=(SoupWireframe&& other);

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    SoupWireframe* GetPtr() {
        return this;
    }

    /**
     * @brief Checks whether the soup wireframe contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Provides the edges in storage or incident order.
     * @return Range borrowing the stored edges.
     */
    const std::vector<glm::vec3>& Edges() const;

    /**
     * @brief Builds the soup wireframe from the current inputs.
     * @param soup Polygon soup borrowed for the operation.
     */
    void Build(Soup* soup);

private:

    /**
     * @brief Edges in storage order.
     */
    std::vector<glm::vec3> edges_;
};

}

#endif
