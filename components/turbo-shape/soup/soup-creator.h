/**
 * @file soup-creator.h
 * @brief Soup creator for polygon soup.
 */

#ifndef TS_SOUP_SOUP_CREATOR_H
#define TS_SOUP_SOUP_CREATOR_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "base/containers/noncopyable.h"
#include "base/containers/scope-mem.h"
#include "span/x-item.h"
#include "span/x-item-container.h"
#include "span/x-item-scaleable-container.h"
#include "span/x-misc.h"
#include "soup.h"

namespace XOS::TS {

/**
 * @brief Collects vertices and polygons before publishing a complete soup.
 */
class SoupCreator final {
public:

    /**
     * @brief Initializes the soup creator with its default state.
     */
    SoupCreator() = default;

    /**
     * @brief Reports the number of reserve vertices.
     * @param count Number of entries to process.
     */
    void ReserveVerticesCount(size_t count);

    /**
     * @brief Reports the number of reserve vertices color.
     * @param count Number of entries to process.
     */
    void ReserveVerticesColorCount(size_t count);

    /**
     * @brief Reports the number of reserve faces.
     * @param count Number of entries to process.
     */
    void ReserveFacesCount(size_t count);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @return Index assigned to the new element.
     */
    uint32_t AddVertex(float x, float y, float z);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param v3 Fourth vertex.
     * @return Index assigned to the new element.
     */
    uint32_t AddVertex(const glm::vec3& v3);

    /**
     * @brief Adds the color.
     * @param r Radius in model units.
     * @param g Float used for this operation.
     * @param b Second operand.
     */
    void AddColor(float r, float g, float b);

    /**
     * @brief Appends one triangle with the given winding.
     * @param i0 First corner in boundary order.
     * @param i1 Second corner in boundary order.
     * @param i2 Third corner in boundary order.
     * @return Index assigned to the new element.
     */
    uint32_t AddTriangle(uint32_t i0, uint32_t i1, uint32_t i2);

    /**
     * @brief Appends one quadrilateral with the given winding.
     * @param i0 First corner in boundary order.
     * @param i1 Second corner in boundary order.
     * @param i2 Third corner in boundary order.
     * @param i3 Fourth corner in boundary order.
     * @return Index assigned to the new element.
     */
    uint32_t AddQuad(uint32_t i0, uint32_t i1, uint32_t i2, uint32_t i3);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param vertices Vertex data in traversal order.
     * @param count Number of entries to process.
     * @return Index assigned to the new element.
     */
    uint32_t AddFace(const int* vertices, size_t count);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param vertices Vertex data in traversal order.
     * @param count Number of entries to process.
     * @return Index assigned to the new element.
     */
    uint32_t AddFace(const uint32_t* vertices, size_t count);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param vertices Vertex data in traversal order.
     * @return Index assigned to the new element.
     */
    uint32_t AddFace(const std::vector<int>& vertices);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param vertices Vertex data in traversal order.
     * @return Index assigned to the new element.
     */
    uint32_t AddFace(const std::vector<uint32_t>& vertices);

    /**
     * @brief Adds the face manual begin.
     * @param count Number of entries to process.
     */
    void AddFaceManualBegin(size_t count);

    /**
     * @brief Adds the face manual vertex index.
     * @param index Zero-based element index.
     */
    void AddFaceManualVertexIndex(uint32_t index);

    /**
     * @brief Adds the face manual end.
     */
    void AddFaceManualEnd();

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param matrix Transformation matrix.
     */
    void Transform(const glm::mat4& matrix);

    /**
     * @brief Builds the soup creator from the current inputs.
     * @param soup Polygon soup borrowed for the operation.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Build(Soup* soup);

    /**
     * @brief Builds the soup creator from the current inputs.
     * @return Shared result, or null when the input cannot be converted.
     */
    std::shared_ptr<Soup> Build();

private:

    /**
     * @brief Vertex data in storage order.
     */
    Span::XScaleableContainer<Span::Vec3F32> vertices_;

    /**
     * @brief Vertices color.
     */
    Span::XScaleableContainer<Span::Vec3F32> vertices_color_;

    /**
     * @brief Packed vertex indices in polygon order.
     */
    Span::XScaleableContainer<uint32_t> faces_indices_;

    /**
     * @brief Faces vertices start.
     */
    Span::XScaleableContainer<uint32_t> faces_vertices_start_;

    /**
     * @brief Number of corners for each polygon.
     */
    Span::XScaleableContainer<uint32_t> faces_vertices_count_;

    /**
     * @brief Number of vertices entries.
     */
    size_t vertices_count_ = 0;
};

}

#endif
