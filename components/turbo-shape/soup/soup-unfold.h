/**
 * @file soup-unfold.h
 * @brief Soup unfold for polygon soup.
 */

#ifndef TS_SOUP_SOUP_UNFOLD_H
#define TS_SOUP_SOUP_UNFOLD_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/containers/noncopyable.h"
#include "base/containers/scope-mem.h"
#include "span/x-item.h"
#include "span/x-item-container.h"
#include "soup.h"

namespace XOS::TS {

/**
 * @brief Soup unfold for polygon soup.
 */
class SoupUnfold final {
public:

    /**
     * @brief Initializes the soup unfold with its default state.
     */
    SoupUnfold() = default;

    /**
     * @brief Computes a planar parameterization of the selected faces.
     * @param soup Polygon soup borrowed for the operation.
     * @param result Destination for the result.
     * @return True if the requested operation succeeds.
     */
    bool Unfold(const Soup* soup, Soup* result);

    /**
     * @brief Attempts to unfold.
     * @param soup Polygon soup borrowed for the operation.
     * @param result Destination for the result.
     * @return True on success, false if the input or operation is invalid.
     */
    static bool TryUnfold(const Soup* soup, Soup* result) {
        SoupUnfold soupUnfold;
        return soupUnfold.Unfold(soup, result);
    }

private:

    /**
     * @brief Builds the soup unfold from the current inputs.
     * @param verticesCount Number of stored vertices.
     * @param facesIndicesCount Faces indices count.
     */
    void Build(size_t verticesCount, size_t facesIndicesCount);

    /**
     * @brief Copies the vnc.
     * @param dst Destination position or buffer.
     * @param src Source position or buffer.
     */
    void CopyVNC(size_t dst, size_t src);

    /**
     * @brief Copies the UV.
     * @param dst Destination position or buffer.
     * @param src Source position or buffer.
     */
    void CopyUV(size_t dst, size_t src);

    /**
     * @brief Polygon soup associated with the current operation.
     */
    const Soup* soup_ = nullptr;

    /**
     * @brief Vertex data in storage order.
     */
    Span::XContainer<Span::Vec3F32> vertices_;

    /**
     * @brief Vertices normal.
     */
    Span::XContainer<Span::Vec3F32> vertices_normal_;

    /**
     * @brief Vertices color.
     */
    Span::XContainer<Span::Vec3F32> vertices_color_;

    /**
     * @brief Vertices UV.
     */
    Span::XContainer<Span::Vec2F32> vertices_uv_;

    /**
     * @brief Packed vertex indices in polygon order.
     */
    Span::XContainer<uint32_t> faces_indices_;
};

}

#endif
