/**
 * @file tris-builder.h
 * @brief Tris builder for triangle mesh.
 */

#ifndef TS_TRIS_TRIS_BUILDER_H
#define TS_TRIS_TRIS_BUILDER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "tris.h"

namespace XOS::TS {

/**
 * @brief Tris builder for indexed triangles.
 */
class TrisBuilder final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the tris builder with its default state.
     */
    TrisBuilder();

    /**
     * @brief Reserves space for the input positions.
     * @param count Number of entries to process.
     */
    void PreallocVerticesMem(size_t count);

    /**
     * @brief Reserves space for triangle corner indices.
     * @param count Number of entries to process.
     */
    void PreallocIndicesMem(size_t count);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void AddVertex(float x, float y, float z);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param point Point in model coordinates.
     */
    void AddVertex(const glm::vec3& point);

    /**
     * @brief Appends the vertex.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void AppendVertex(float x, float y, float z);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param i0 Int used for this operation.
     * @param i1 Int used for this operation.
     * @param i2 Int used for this operation.
     */
    void AddFace(int i0, int i1, int i2);

    /**
     * @brief Submits the supplied work for execution.
     * @return Shared ownership of the resulting tris.
     */
    std::shared_ptr<Tris> Commit();

private:

    /**
     * @brief Shared ownership of the tris.
     */
    std::shared_ptr<Tris> tris_;
};

}

#endif
