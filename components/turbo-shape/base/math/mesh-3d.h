/**
 * @file mesh-3d.h
 * @brief Mesh 3d for geometry primitives.
 */

#ifndef TS_BASE_MATH_MESH_3D_H
#define TS_BASE_MATH_MESH_3D_H

#include "base/require.h"
#include "base/containers/unique-id.h"
#include "scalar.h"
#include "vector.h"

namespace XOS::TS::Math {

/**
 * @brief Stores an indexed triangle mesh with optional corner normals, colors and opacity.
 */
class Mesh3D {
public:

    /**
     * @brief Initializes the mesh3D with its default state.
     */
    Mesh3D() = default;

    /**
     * @brief Constructs the mesh3D from an existing instance.
     * @param other Instance to copy or compare.
     */
    Mesh3D(const Mesh3D& other)
        : vertices_(other.vertices_),
          indices_(other.indices_),
          opacities_(other.opacities_),
          paints_(other.paints_),
          corner_normals_(other.corner_normals_) {
    }

    /**
     * @brief Transfers the mesh3D state from another instance.
     * @param other Instance whose contents can be moved.
     */
    Mesh3D(Mesh3D&& other) noexcept
        : vertices_(std::move(other.vertices_)),
          indices_(std::move(other.indices_)),
          opacities_(std::move(other.opacities_)),
          paints_(std::move(other.paints_)),
          corner_normals_(std::move(other.corner_normals_)) {
    }

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    Mesh3D& operator=(const Mesh3D& other) {
        if (this != &other) {
            vertices_       = other.vertices_;
            indices_        = other.indices_;
            opacities_      = other.opacities_;
            paints_         = other.paints_;
            corner_normals_ = other.corner_normals_;
        }

        return *this;
    }

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    Mesh3D& operator=(Mesh3D&& other) noexcept {
        if (this != &other) {
            vertices_       = std::move(other.vertices_);
            indices_        = std::move(other.indices_);
            opacities_      = std::move(other.opacities_);
            paints_         = std::move(other.paints_);
            corner_normals_ = std::move(other.corner_normals_);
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
    Mesh3D* GetPtr() {
        return this;
    }

    /**
     * @brief Checks whether the mesh3D contains no elements.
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
     * @brief Checks whether the incident elements form a single connected fan.
     * @return True if the incident elements form one connected fan.
     */
    [[nodiscard]] bool IsManifold() const;

private:

    /**
     * @brief UID.
     */
    const uint64_t uid_ = XOS::TS::Base::UniqueID::Next();

public:

    /**
     * @brief Vertex data in storage order.
     */
    std::vector<glm::vec3> vertices_;

    /**
     * @brief Indices into the associated vertex or element storage.
     */
    std::vector<uint32_t> indices_;

    /**
     * @brief Opacities in storage order.
     */
    std::vector<float> opacities_;

    /**
     * @brief Paints in storage order.
     */
    std::vector<float> paints_;

    /**
     * @brief Corner normals in storage order.
     */
    std::vector<glm::vec3> corner_normals_;
};

}

#endif
