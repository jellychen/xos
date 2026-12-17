/**
 * @file tris.h
 * @brief Tris for triangle mesh.
 */

#ifndef TS_TRIS_TRIS_H
#define TS_TRIS_TRIS_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Maintains triangle indices, coordinates and repair operations.
 */
class Tris final : public XOS::TS::Base::Noncopyable {
    friend class TrisQuad;
    friend class TrisBuilder;
    friend class TrisManifold;

public:

    /**
     * @brief Initializes the tris with its default state.
     */
    Tris() = default;

    /**
     * @brief Initializes the tris from the supplied parameters.
     * @param verticesCount Number of stored vertices.
     * @param indicesCount Number of valid index entries.
     */
    Tris(size_t verticesCount, size_t indicesCount);

    /**
     * @brief Transfers the tris state from another instance.
     * @param other Instance whose contents can be moved.
     */
    Tris(Tris&& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    Tris& operator=(Tris&& other);

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    Tris* GetPtr() {
        return this;
    }

    /**
     * @brief Creates the from soup.
     * @param soup Polygon soup borrowed for the operation.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<Tris> MakeFromSoup(Soup* soup);

    /**
     * @brief Checks whether the tris contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param matrix Transformation matrix.
     */
    void Transform(const glm::mat4& matrix);

    /**
     * @brief Provides the vertices in storage or incident order.
     * @return Borrowed vertices reference, valid while the underlying storage is unchanged.
     */
    const std::vector<glm::vec3>& Vertices() const;

    /**
     * @brief Retrieves the indices of the tris.
     * @return Borrowed indices reference, valid while the underlying storage is unchanged.
     */
    const std::vector<uint32_t>& Indices() const;

    /**
     * @brief Counts the stored vertices.
     * @return Number of active vertices.
     */
    size_t VerticesCount() const;

    /**
     * @brief Reports the number of indices.
     * @return Number of indices in the active range.
     */
    size_t IndicesCount() const;

    /**
     * @brief Tests oriented edge incidence and a single connected fan at every vertex.
     * @param requireClosed Reject all boundary edges when true.
     * @return True for nonempty, finite triangles with manifold connectivity.
     * @details This topological test does not certify absence of geometric self-contact.
     */
    [[nodiscard]] bool IsManifold(bool requireClosed = false) const;

    /**
     * @brief Exports positions and indexed polygon loops into a soup.
     * @return Shared result, or null when the input cannot be converted.
     */
    std::shared_ptr<Soup> ToSoup() const;

    /**
     * @brief Retrieves the fix manifold and to soup of the tris.
     * @return Shared ownership of the resulting soup.
     */
    std::shared_ptr<Soup> FixManifoldAndToSoup() const;

private:

    /**
     * @brief Vertex data in storage order.
     */
    std::vector<glm::vec3> vertices_;

    /**
     * @brief Indices into the associated vertex or element storage.
     */
    std::vector<uint32_t> indices_;
};

}

#endif
