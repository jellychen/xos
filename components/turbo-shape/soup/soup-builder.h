/**
 * @file soup-builder.h
 * @brief Soup builder for polygon soup.
 */

#ifndef TS_SOUP_SOUP_BUILDER_H
#define TS_SOUP_SOUP_BUILDER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/scalar.h"
#include "soup.h"

namespace XOS::TS {

/**
 * @brief Builds polygon buffers whose storage can be transferred to a soup.
 */
class SoupBuilder final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup builder from the supplied parameters.
     * @param verticesCount Number of stored vertices.
     * @param indicesCount Number of valid index entries.
     * @param facesCount Number of polygons.
     */
    SoupBuilder(size_t verticesCount, size_t indicesCount, size_t facesCount);

    /**
     * @brief Releases the resources held by this soup builder.
     */
    ~SoupBuilder() = default;

    /**
     * @brief Retrieves the create of the soup builder.
     * @return Shared result, or null when the input cannot be converted.
     */
    std::shared_ptr<Soup> Create();

    /**
     * @brief Provides the vertices in storage or incident order.
     * @return Borrowed pointer to the vertices, valid while its owner retains the storage.
     */
    float* Vertices() const;

    /**
     * @brief Retrieves the faces indices of the soup builder.
     * @return Borrowed pointer to the faces indices, valid while its owner retains the storage.
     */
    uint32_t* FacesIndices() const;

    /**
     * @brief Reports the number of faces indices.
     * @return Borrowed pointer to the faces indices count, valid while its owner retains the
     *     storage.
     */
    uint32_t* FacesIndicesCount() const;

private:

    /**
     * @brief Owned vertices buffer storage.
     */
    std::unique_ptr<Span::Vec3F32[]> vertices_buffer_;

    /**
     * @brief Indices into the associated vertex or element storage.
     */
    std::unique_ptr<uint32_t[]> indices_;

    /**
     * @brief Number of faces indices entries.
     */
    std::unique_ptr<uint32_t[]> faces_indices_count_;

    /**
     * @brief Number of vertices entries, Number of indices entries, Number of faces entries.
     */
    size_t vertices_count_ = 0, indices_count_ = 0, faces_count_ = 0;
};

}

#endif
