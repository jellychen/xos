/**
 * @file indices.h
 * @brief Indices for polygon soup.
 */

#ifndef TS_SOUP_TESS_INDICES_H
#define TS_SOUP_TESS_INDICES_H

#include "base/require.h"
#include "soup/span/x-item.h"
#include "soup/span/x-item-container.h"
#include "soup/span/x-item-scaleable-container.h"

#include <span>

namespace XOS::TS {

class SoupTriangulator;
class SoupTriangulatorZigzag;

/**
 * @brief Soup triangles indices container for polygon soup.
 */
class SoupTrianglesIndicesContainer final {
    friend class SoupTriangulator;
    friend class SoupTriangulatorZigzag;

public:

    /**
     * @brief Initializes the soup triangles indices container with its default state.
     */
    SoupTrianglesIndicesContainer();

    /**
     * @brief Transfers the soup triangles indices container state from another instance.
     * @param other Instance whose contents can be moved.
     */
    SoupTrianglesIndicesContainer(SoupTrianglesIndicesContainer&& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    SoupTrianglesIndicesContainer& operator=(SoupTrianglesIndicesContainer&& other);

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    SoupTrianglesIndicesContainer* GetPtr() {
        return this;
    }

    /**
     * @brief Borrows a reusable index buffer on the current thread.
     * @param clear Whether to discard all previous entries before returning the buffer.
     * @return Non-owning pointer valid until thread exit. Entries may change on the next call.
     */
    static SoupTrianglesIndicesContainer* Singleton(bool clear = false);

    /**
     * @brief Clears the scratch buffer owned by the calling thread.
     */
    static void SingletonClear();

    /**
     * @brief Checks whether the soup triangles indices container contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Counts the stored polygons.
     * @return Number of active polygons.
     */
    size_t FacesCount() const;

    /**
     * @brief Retrieves the face indices start of the soup triangles indices container.
     * @return Borrowed face indices start reference, valid while the underlying storage is
     *     unchanged.
     */
    const Span::XScaleableContainer<uint32_t>& FaceIndicesStart() const {
        return face_indices_start_;
    }

    /**
     * @brief Reports the number of face indices.
     * @return Borrowed face indices count reference, valid while the underlying storage is
     *     unchanged.
     */
    const Span::XScaleableContainer<uint32_t>& FaceIndicesCount() const {
        return face_indices_count_;
    }

    /**
     * @brief Retrieves the indices of the soup triangles indices container.
     * @return Borrowed indices reference, valid while the underlying storage is unchanged.
     */
    const Span::XScaleableContainer<uint32_t>& Indices() const {
        return indices_;
    }

    /**
     * @brief Borrows optional direct-mode texture samples in triangle corner order.
     * @return Empty without a chart. Corner data takes priority over a vertex layer.
     */
    [[nodiscard]] std::span<const Span::Vec2F32> TriangleUV() const noexcept {
        return {triangle_uv_.Data(), triangle_uv_.Count()};
    }

private:

    /**
     * @brief Three consecutive indices describe one triangle.
     */
    Span::XScaleableContainer<uint32_t> indices_;

    /**
     * @brief Optional texture stream aligned to indices, including repeated vertices.
     */
    Span::XScaleableContainer<Span::Vec2F32> triangle_uv_;

    /**
     * @brief First triangle index offset for each face.
     */
    Span::XScaleableContainer<uint32_t> face_indices_start_;

    /**
     * @brief Number of triangle indices contributed by each face.
     */
    Span::XScaleableContainer<uint32_t> face_indices_count_;
};

}

#endif
