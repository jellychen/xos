/**
 * @file mesh-2d.h
 * @brief Mesh 2d for geometry primitives.
 */

#ifndef TS_BASE_MATH_MESH_2D_H
#define TS_BASE_MATH_MESH_2D_H

#include "base/require.h"
#include "base/containers/unique-id.h"
#include "scalar.h"
#include "vector.h"

namespace XOS::TS::Math {

/**
 * @brief Mesh2D for geometry.
 */
class Mesh2D {
public:

    /**
     * @brief Initializes the mesh2D with its default state.
     */
    Mesh2D() = default;

    /**
     * @brief Constructs the mesh2D from an existing instance.
     * @param other Instance to copy or compare.
     */
    Mesh2D(const Mesh2D& other) : vertices_(other.vertices_), indices_(other.indices_) {
    }

    /**
     * @brief Transfers the mesh2D state from another instance.
     * @param other Instance whose contents can be moved.
     */
    Mesh2D(Mesh2D&& other) noexcept
        : vertices_(std::move(other.vertices_)), indices_(std::move(other.indices_)) {
    }

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    Mesh2D& operator=(const Mesh2D& other) {
        if (this != &other) {
            vertices_ = other.vertices_;
            indices_  = other.indices_;
        }

        return *this;
    }

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    Mesh2D& operator=(Mesh2D&& other) noexcept {
        if (this != &other) {
            vertices_ = std::move(other.vertices_);
            indices_  = std::move(other.indices_);
        }

        return *this;
    }

    /**
     * @brief Retrieves the UID.
     * @return Computed uint64 t.
     */
    [[nodiscard]] uint64_t GetUID() const noexcept {
        return uid_;
    }

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    Mesh2D* GetPtr() {
        return this;
    }

private:

    /**
     * @brief UID.
     */
    const uint64_t uid_ = XOS::TS::Base::UniqueID::Next();

public:

    /**
     * @brief Checks whether the mesh2D contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Counts the stored vertices.
     * @return Number of active vertices.
     */
    uint32_t VerticesCount() const;

    /**
     * @brief Reports the number of indices.
     * @return Number of indices in the active range.
     */
    uint32_t IndicesCount() const;

    /**
     * @brief Vertex data in storage order.
     */
    std::vector<glm::vec2> vertices_;

    /**
     * @brief Indices into the associated vertex or element storage.
     */
    std::vector<uint32_t> indices_;
};

}

#endif
