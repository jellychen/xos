/**
 * @file csg-polygon-builder.h
 * @brief Csg polygon builder for solid boolean operations.
 */

#ifndef TS_BOOLEAN_CSG_POLYGON_BUILDER_H
#define TS_BOOLEAN_CSG_POLYGON_BUILDER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "constants.h"
#include "csg-polygon.h"

namespace XOS::TS {

/**
 * @brief CSG polygon builder for boundary representation booleans.
 */
class CsgPolygonBuilder final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the CSG polygon builder with its default state.
     */
    CsgPolygonBuilder();

    /**
     * @brief Releases the resources held by this CSG polygon builder.
     */
    ~CsgPolygonBuilder();

    /**
     * @brief Reserves capacity for subsequent insertions.
     * @param points Points in model coordinates.
     * @param corners Polygon corners in boundary order.
     * @param faces Faces participating in the operation.
     */
    void Reserve(size_t points, size_t corners, size_t faces);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @return Index assigned to the new element.
     */
    int AddVertex(float x, float y, float z);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param position Position in model coordinates.
     * @return Index assigned to the new element.
     */
    int AddVertex(const float position[3]);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param v Vector in the active coordinate frame.
     * @return Index assigned to the new element.
     */
    int AddVertex(const glm::vec3& v);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param indices Ordered index buffer.
     */
    void AddFace(std::span<const int> indices);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param indices Ordered index buffer.
     */
    void AddFace(const std::vector<int>& indices);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param a First operand.
     * @param b Second operand.
     * @param c Third operand.
     */
    void AddFace(int a, int b, int c);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param a First operand.
     * @param b Second operand.
     * @param c Third operand.
     * @param d Distance or scalar coefficient.
     */
    void AddFace(int a, int b, int c, int d);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param indices Ordered index buffer.
     * @param count Number of entries to process.
     */
    void AddFace(const uint32_t* indices, size_t count);

    /**
     * @brief Builds the raw.
     * @return Borrowed pointer to the raw, valid while its owner retains the storage.
     */
    CsgPolygon* BuildRaw();

    /**
     * @brief Builds the CSG polygon builder from the current inputs.
     * @return Shared result, or null when the input cannot be converted.
     */
    std::shared_ptr<CsgPolygon> Build();

private:

    /**
     * @brief Shared ownership of the boundary.
     */
    std::shared_ptr<Detail::Boundary> boundary_;

    /**
     * @brief Retrieves the edit of the CSG polygon builder.
     * @return Borrowed edit reference, valid while the underlying storage is unchanged.
     */
    Detail::Boundary& Edit();
};

}

#endif
